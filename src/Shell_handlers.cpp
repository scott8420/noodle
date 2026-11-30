#include "Shell.hpp"
#include "model/Verbs.hpp"

#include <memory>
#include <glibmm/main.h>
#include "AboutWindow.hpp"
#include "ShortcutsDialog.hpp"
#include "Log.hpp"
#include "Registry.hpp"
#include "core/Recents.hpp"
#include "model/io/Bundle.hpp"
#include "model/io/Interchange.hpp"

#include <gtkmm/filedialog.h>
#include <giomm/asyncresult.h>
#include <giomm/file.h>
#include <giomm/liststore.h>
#include <gtkmm/filefilter.h>

#include <filesystem>

// Shell_handlers.cpp -- HANDLERS. Slot bodies: what a user action actually does.
// Each is small and single-concern; orchestration it shares lives in helpers.

namespace noodle {

void Shell::on_recent_open(const std::string& path) {  // handler: open a recent map
    if (path.empty()) return;
    // A vanished (or no longer a map) folder self-prunes; a live one opens and
    // is promoted back to the front.
    if (!model::io::is_bundle(path)) {
        core::recents_remove(m_recents, path);
        core::save_recents(m_recents_file, m_recents);
        rebuild_recents_menu();
        if (auto lg = log::get(log::Area::Recents)) lg->warn("open '{}': gone -- pruned", path);
        show_error("That map is gone", path + "\nis no longer a Noodle map. It was taken off the list.");
        return;
    }
    confirm_discard([this, path] { open_bundle(path); });
}

void Shell::on_recent_clear() {  // handler: empty the recents list
    m_recents.clear();
    core::save_recents(m_recents_file, m_recents);
    rebuild_recents_menu();
}

void Shell::on_dump_registry() {  // handler: print the live widget tree
    // The debuggability payoff, on demand. Same call works from a gdb prompt.
    registry::dump();
}

void Shell::on_shortcuts() {  // handler: open the keyboard reference
    // Same lifetime stone as About: build once, re-present. The window's CONTENT
    // is not written here -- it renders by walking core::shortcut_registry(),
    // the same list bind_accelerators() wires from, so the two can't drift.
    if (!m_shortcuts) m_shortcuts = std::make_unique<ShortcutsDialog>();
    m_shortcuts->show(*this);
}

void Shell::on_about() {  // handler: open the About window (dialog-lifetime exemplar)
    // Lazily build once, then re-present. Hide-on-close singleton (CANON:
    // "Lifetime shape is design") -- the X hides it, so one instance lives for
    // the session and its named children never re-register.
    if (!m_about) m_about = std::make_unique<AboutWindow>(*this);
    m_about->present();
}

// ─────────────────────────────────────────────────────────────────────────────
// Undo / Redo -- the journal hands back the selection the step had; the canvas
// takes it (store keys: "i:<uuid>", "t:<uuid>", "p:canvas|<uuid>").
// ─────────────────────────────────────────────────────────────────────────────
void Shell::on_undo() {  // handler: take the last step back
    const auto r = m_journal.undo();
    if (!r.done) return;
    view_apply(r.selection);
    if (auto lg = log::get(log::Area::Shell)) lg->info("undo: {}", r.label);
}

void Shell::on_redo() {  // handler: put the undone step back
    const auto r = m_journal.redo();
    if (!r.done) return;
    view_apply(r.selection);
    if (auto lg = log::get(log::Area::Shell)) lg->info("redo: {}", r.label);
}

// ─────────────────────────────────────────────────────────────────────────────
// s003 -- File. A map is a .noodle FOLDER, so Open picks a folder and Save As
// asks for a name and makes <name>.noodle (model/io/Bundle). Nothing that
// would lose unsaved work happens without "Save changes?" first.
// ─────────────────────────────────────────────────────────────────────────────
void Shell::on_new() {  // handler: an empty map
    confirm_discard([this] {
        {
            model::Map::Loading load(m_map);   // a new document is not a step
            m_map.reset();
        }
        m_doc.clear();
        after_replace();
        if (auto lg = log::get(log::Area::Io)) lg->info("new map");
    });
}

// s016: File > Close Map (Ctrl+W). "Save changes?" first, then no map: the
// welcome page (New / Open / Example / the recent maps). The window stays;
// Ctrl+Q quits.
void Shell::on_close_map() {  // handler
    if (m_closed) return;
    confirm_discard([this] {
        {
            model::Map::Loading load(m_map);   // not a step
            m_map.reset();
        }
        m_doc.clear();
        after_replace();
        set_closed(true);
        if (auto lg = log::get(log::Area::Io)) lg->info("closed the map");
    });
}

void Shell::on_open() {  // handler: pick a .noodle folder
    confirm_discard([this] {
        auto dialog = Gtk::FileDialog::create();
        dialog->set_title("Open a Noodle map (a .noodle folder)");
        dialog->set_modal(true);
        dialog->select_folder(*this, [this, dialog](const Glib::RefPtr<Gio::AsyncResult>& result) {
            try {
                auto dir = dialog->select_folder_finish(result);
                if (dir && !dir->get_path().empty()) open_bundle(dir->get_path());
            } catch (const Glib::Error& e) {
                if (auto lg = log::get(log::Area::Io)) lg->info("open: dismissed ({})", e.what());
            }
        });
    });
}

// s015: Noodle was handed a path (noodle Mine.noodle, Files -> map.noodlemap,
// a second `noodle X.noodle` forwarded to this window over D-Bus). The same
// rules as File > Open: ask before losing changes, refuse what isn't a map.
void Shell::open_from_outside(const std::filesystem::path& p) {  // handler
    const auto dir = model::io::bundle_for(p);
    if (!dir) {
        if (auto lg = log::get(log::Area::Io)) lg->warn("open from outside: '{}' is not a map", p.string());
        show_error("Can't open that", p.filename().string() +
                   " is not a Noodle map.\nA map is a .noodle folder (or the map.noodlemap file inside one).");
        return;
    }
    std::error_code ec;
    if (!m_doc.empty() && std::filesystem::equivalent(m_doc, *dir, ec)) {
        if (auto lg = log::get(log::Area::Io)) lg->info("open from outside: '{}' is already open", dir->string());
        return;   // already the map on screen: just come forward (App presents)
    }
    confirm_discard([this, d = *dir] { open_bundle(d); });
}

void Shell::on_save() {  // handler: to its bundle, or ask where
    if (m_doc.empty()) { on_save_as(); return; }
    save_to(m_doc);
}

void Shell::on_save_as() {  // handler: a name -> <name>.noodle
    auto dialog = Gtk::FileDialog::create();
    dialog->set_title("Save the map as");
    dialog->set_modal(true);
    const std::string base = m_map.title().empty() ? std::string("Untitled") : m_map.title();
    dialog->set_initial_name(m_doc.empty() ? base + model::io::kBundleExt : m_doc.filename().string());
    dialog->save(*this, [this, dialog](const Glib::RefPtr<Gio::AsyncResult>& result) {
        try {
            auto file = dialog->save_finish(result);
            if (!file || file->get_path().empty()) return;
            const auto dir = model::io::with_ext(file->get_path());
            std::error_code ec;
            // The chooser may offer to "replace" a folder; only a map may be replaced.
            if (std::filesystem::exists(dir, ec) && !model::io::is_bundle(dir) &&
                !(std::filesystem::is_directory(dir, ec) && std::filesystem::is_empty(dir, ec))) {
                show_error("Can't save there", dir.string() + "\nexists and is not a Noodle map.");
                return;
            }
            save_to(dir);
        } catch (const Glib::Error& e) {
            if (auto lg = log::get(log::Area::Io)) lg->info("save-as: dismissed ({})", e.what());
        }
    });
}

void Shell::on_open_example() {  // handler
    confirm_discard([this] { open_example(); });
}

void Shell::on_tidy() {  // handler: canvas -- forget the hand positions (one step), settle; Space -- settle into orbit (s008, not a step)
    if (in_space()) m_space.tidy();
    else if (m_view == View::Canvas) m_canvas.tidy();   // s011: the Outline / Board have nothing to tidy
}

bool Shell::on_close_request() {  // handler: the window's X / Ctrl+Q
    if (!m_dirty || m_closing) {
        // s014: closing for real -- an unsaved map's pictures go with it.
        // (Here, not only in ~Shell: the application never deletes its window.)
        std::error_code ec;
        if (!m_unsaved.empty()) std::filesystem::remove_all(m_unsaved, ec);
        return false;                           // false: let it close
    }
    confirm_discard([this] { m_closing = true; close(); });
    return true;                                // true: not yet
}

// ── The edge drawers ────────────────────────────────────────────────────────
// The rule (one open at a time) is core::Drawers'; these only ask it and paint.
void Shell::on_toggle_left_drawer() {   // handler: tab / F9 / menu
    if (m_drawers.toggle(core::Drawers::Side::Left)) apply_drawers();
}

void Shell::on_toggle_right_drawer() {  // handler: tab / Shift+F9 / menu
    if (m_drawers.toggle(core::Drawers::Side::Right)) apply_drawers();
}

void Shell::on_close_drawers() {        // handler: scrim click / Esc
    if (m_drawers.close()) apply_drawers();
}

// ── s012 (M8): import / export ──────────────────────────────────────────────

void Shell::on_import() {  // handler: a file from another program -> a new map
    confirm_discard([this] {
        auto dialog = Gtk::FileDialog::create();
        dialog->set_title("Import an outline or a spreadsheet");
        dialog->set_modal(true);
        auto filters = Gio::ListStore<Gtk::FileFilter>::create();
        auto all = Gtk::FileFilter::create();
        all->set_name("Outlines and spreadsheets (OPML, Markdown, CSV)");
        for (const char* p : {"*.opml", "*.OPML", "*.md", "*.MD", "*.markdown", "*.txt", "*.csv", "*.CSV", "*.xml"})
            all->add_pattern(p);
        filters->append(all);
        const std::pair<const char*, std::vector<const char*>> kinds[] = {
            {"OPML outline", {"*.opml", "*.OPML", "*.xml"}},
            {"Markdown", {"*.md", "*.MD", "*.markdown", "*.txt"}},
            {"CSV spreadsheet", {"*.csv", "*.CSV"}},
        };
        for (const auto& [name, pats] : kinds) {
            auto f = Gtk::FileFilter::create();
            f->set_name(name);
            for (const char* p : pats) f->add_pattern(p);
            filters->append(f);
        }
        dialog->set_filters(filters);
        dialog->set_default_filter(all);
        dialog->open(*this, [this, dialog](const Glib::RefPtr<Gio::AsyncResult>& result) {
            try {
                auto file = dialog->open_finish(result);
                if (file && !file->get_path().empty()) import_from(file->get_path());
            } catch (const Glib::Error& e) {
                if (auto lg = log::get(log::Area::Io)) lg->info("import: dismissed ({})", e.what());
            }
        });
    });
}

void Shell::on_export(Export what) {  // handler: pick a name, then export_to
    const char* ext = ".png";
    const char* title = "Export";
    switch (what) {
        case Export::Opml:      ext = ".opml"; title = "Export the outline as OPML"; break;
        case Export::Markdown:  ext = ".md";   title = "Export the outline as Markdown"; break;
        case Export::Csv:       ext = ".csv";  title = "Export the ideas as a spreadsheet (CSV)"; break;
        case Export::CanvasPng: ext = ".png";  title = "Export the canvas as a picture (PNG)"; break;
        case Export::CanvasSvg: ext = ".svg";  title = "Export the canvas as a picture (SVG)"; break;
        case Export::CanvasPdf: ext = ".pdf";  title = "Export the canvas as a picture (PDF)"; break;
        case Export::SpacePng:  ext = ".png";  title = "Export a snapshot of the Space view (PNG)"; break;
        case Export::SpaceWebm: ext = ".webm"; title = "Export a fly-through of the Space view (WebM video)"; break;
    }
    if (m_map.idea_count() == 0) { show_error("Nothing to export", "The map is empty."); return; }
    auto dialog = Gtk::FileDialog::create();
    dialog->set_title(title);
    dialog->set_modal(true);
    std::string name = export_stem();
    if (what == Export::SpacePng) name += " (Space)";
    if (what == Export::SpaceWebm) name += " (fly-through)";
    dialog->set_initial_name(name + ext);
    if (!m_doc.empty()) dialog->set_initial_folder(Gio::File::create_for_path(m_doc.parent_path().string()));
    const std::string want = ext;
    dialog->save(*this, [this, dialog, what, want](const Glib::RefPtr<Gio::AsyncResult>& result) {
        try {
            auto file = dialog->save_finish(result);
            if (!file || file->get_path().empty()) return;
            std::filesystem::path p = file->get_path();
            // The name typed without its ending gets it (a .png that is a PNG).
            if (model::io::lower(p.extension().string()) != want) p += want;
            export_to(what, p);
        } catch (const Glib::Error& e) {
            if (auto lg = log::get(log::Area::Io)) lg->info("export: dismissed ({})", e.what());
        }
    });
}

}  // namespace noodle
