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

#include <gtkmm/filedialog.h>
#include <giomm/asyncresult.h>
#include <giomm/file.h>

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
    if (!m_dirty || m_closing) return false;   // false: let it close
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

}  // namespace noodle
