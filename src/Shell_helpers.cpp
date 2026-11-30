#include "Shell.hpp"
#include "ImageStore.hpp"
#include "model/Hops.hpp"
#include "core/Recents.hpp"
#include "core/Prefs.hpp"
#include "model/io/Bundle.hpp"
#include "Log.hpp"
#include "model/Examples.hpp"
#include "model/io/Json.hpp"
#include "model/io/Interchange.hpp"
#include <giomm/resource.h>

#include <gtkmm/label.h>
#include <gtkmm/alertdialog.h>
#include <gtkmm/filedialog.h>
#include <giomm/file.h>
#include <gtkmm/editable.h>
#include <gtkmm/textview.h>
#include <glibmm/main.h>
#include <giomm/menuitem.h>
#include <glibmm/miscutils.h>
#include <glibmm/variant.h>

#include <filesystem>

// Shell_helpers.cpp -- HELPERS. Reusable orchestration called from zones,
// bindings, and handlers: the recents seam (path resolution, persist, and the
// two-surface repaint).

namespace noodle {

std::string Shell::recents_file() const {  // helper: XDG path (UI-side resolution)
    // The UI resolves the XDG dir (Glib here) and hands the core a plain path --
    // the core stays GTK-free (docs/two-layer-seam.md).
    return (std::filesystem::path(Glib::get_user_data_dir()) / "noodle" / "recent-maps.json")
        .string();
}

// s010: the look prefs (the glow strength). The UI resolves the XDG config dir,
// the core reads / writes / clamps (core::Prefs). A slider drag fires many
// changes, so the write waits until it has been still for 400 ms.
void Shell::load_look_prefs() {  // helper
    m_prefs_file = (std::filesystem::path(Glib::get_user_config_dir()) / "noodle" / "prefs.json").string();
    m_space.set_glow(core::load_prefs(m_prefs_file).glow);
    m_space.signal_glow_changed().connect([this] {
        m_prefs_save.disconnect();
        m_prefs_save = Glib::signal_timeout().connect([this] {
            core::Prefs p;
            p.glow = m_space.glow();
            if (!core::save_prefs(m_prefs_file, p))
                if (auto lg = log::get(log::Area::Shell)) lg->warn("could not save {}", m_prefs_file);
            return false;
        }, 400);
    });
}

void Shell::note_recent(const std::string& path) {  // helper: push + persist + repaint
    if (path.empty()) return;
    core::recents_add(m_recents, path);
    core::save_recents(m_recents_file, m_recents);
    rebuild_recents_menu();
}

void Shell::rebuild_recents_menu() {  // helper: repaint the submenu
    if (!m_recents_menu) return;
    m_recents_menu->remove_all();

    // Display name = folder basename, disambiguated (core::recents_labels).
    const auto names = core::recents_labels(m_recents);

    for (std::size_t i = 0; i < m_recents.size(); ++i) {
        auto item = Gio::MenuItem::create(names[i], "");
        item->set_action_and_target(
            "recents.open", Glib::Variant<Glib::ustring>::create(m_recents[i]));
        m_recents_menu->append_item(item);
    }

    auto clear_section = Gio::Menu::create();
    clear_section->append("Clear recent", "recents.clear");
    m_recents_menu->append_section("", clear_section);
    if (m_recents_clear) m_recents_clear->set_enabled(!m_recents.empty());
    m_welcome.set_recents(m_recents, names);   // s016: the welcome page lists the same maps
}

// ─────────────────────────────────────────────────────────────────────────────
// s003 -- the document: starter map, open, save, "Save changes?", the title.
// ─────────────────────────────────────────────────────────────────────────────

// The s001 Colour example, LOADED: not a user choice, not undoable, not
// "unsaved". It is what a first run shows; File > New gives an empty map.
void Shell::load_starter() {  // helper
    {
        model::Map::Loading load(m_map);
        m_map.reset();
        auto add = [&](const char* title, model::Kind k, const std::string& from) {
            model::Idea i;
            i.id = m_map.ids().next();
            i.kind = k;
            i.shape = model::default_shape(k);
            i.title = title;
            i.order = m_map.next_order();
            m_map.put(model::key::idea(i.id), model::Record{i});
            if (!from.empty()) {
                model::Thread t;
                t.id = m_map.ids().next();
                t.a = from;
                t.b = i.id;
                t.order = m_map.next_order();
                m_map.put(model::key::thread(t.id), model::Record{t});
            }
            return i.id;
        };
        const auto colour = add("Colour", model::Kind::Core, {});
        for (const char* n : {"Red", "Green", "Blue"}) add(n, model::Kind::Part, colour);
        m_map.set_focus(colour);
    }
    m_doc.clear();
    after_replace();
}

// Load the bundle at `dir`. The load is tried on a scratch map first: a map
// that won't load (bad JSON, a newer format, ...) is refused with its reason
// and the map on screen is untouched -- load is all-or-nothing (model.md #18).
bool Shell::open_bundle(const std::filesystem::path& dir) {  // helper
    {
        model::Map probe;
        const auto r = model::io::load(probe, dir);
        if (!r.ok) {
            if (auto lg = log::get(log::Area::Io)) lg->warn("open '{}': {}", dir.string(), r.error);
            show_error("Can't open that map", dir.filename().string() + ": " + r.error);
            return false;
        }
    }
    const auto r = model::io::load(m_map, dir);   // Bundle loads under Map::Loading: not a step
    m_doc = dir;
    after_replace();
    note_recent(dir.string());
    if (auto lg = log::get(log::Area::Io))
        lg->info("opened '{}': {} ideas, {} threads", dir.string(), m_map.idea_count(), m_map.thread_count());
    if (!r.missing_images.empty())
        show_error("Some images are missing",
                   std::to_string(r.missing_images.size()) + " image(s) the map names are not in the bundle. "
                   "The ideas keep their references.");
    return true;
}

// s005: the HSV example, from the copy compiled into the binary (the shipped
// resources/examples/HSV.noodle, which the selftest proves equals
// model::examples::build_hsv). It opens like a new, never-saved map: Save asks
// for a name, so the example itself is never written over.
bool Shell::open_example() {  // helper
    std::string text;
    try {
        const auto bytes = Gio::Resource::lookup_data_global(model::examples::kHsvResource);
        gsize n = 0;
        const auto* p = static_cast<const char*>(bytes->get_data(n));
        text.assign(p, n);
    } catch (const Glib::Error& e) {
        show_error("Can't open the example", e.what());
        return false;
    }
    {
        model::Map probe;
        const auto r = model::io::from_json(probe, text);
        if (!r.ok) { show_error("Can't open the example", r.error); return false; }
    }
    model::io::from_json(m_map, text);   // a load (Map::Loading), not a step
    m_doc.clear();
    after_replace();
    m_canvas.fit();
    if (auto lg = log::get(log::Area::Io))
        lg->info("opened the HSV example: {} ideas, {} threads", m_map.idea_count(), m_map.thread_count());
    return true;
}

bool Shell::save_to(const std::filesystem::path& dir) {  // helper
    // `from`: where the map's images live now -- the old bundle on Save As,
    // the unsaved-pictures folder on a first Save (s014: ImageStore's root).
    const auto r = model::io::save(m_map, dir, images().root());
    if (!r.ok) {
        if (auto lg = log::get(log::Area::Io)) lg->error("save '{}': {}", dir.string(), r.error);
        show_error("Can't save the map", r.error);
        return false;
    }
    m_doc = dir;
    m_dirty = false;
    sync_image_root();   // s014: pictures added from now on go into the bundle
    note_recent(dir.string());
    update_title();
    if (auto lg = log::get(log::Area::Io)) lg->info("saved '{}'", dir.string());
    return true;
}

// A different document is on screen: no step carries over, nothing is
// selected, nothing is unsaved.
void Shell::after_replace() {  // helper
    set_closed(false);   // s016: any map on screen ends the welcome page
    m_journal.clear();
    // s014: no step can point at the old map's unsaved pictures any more.
    std::error_code ec;
    std::filesystem::remove_all(m_unsaved, ec);
    sync_image_root();
    m_dirty = false;
    m_canvas.map_replaced();
    m_space.map_replaced();
    m_outline.map_replaced();   // s011
    m_board.map_replaced();
    m_filter.sync();
    update_undo_ui();
    update_title();
}

// s012 (M8): a file from another program becomes a NEW map -- unsaved, no
// bundle (Save asks for a name), with the file's title. It counts as unsaved
// work: closing asks first (docs/import-export.md #2).
bool Shell::import_from(const std::filesystem::path& file) {  // helper
    model::Map probe;
    const auto r = model::io::import_file(probe, file);
    if (!r.ok) {
        if (auto lg = log::get(log::Area::Io)) lg->warn("import '{}': {}", file.string(), r.error);
        show_error("Can't import that file", file.filename().string() + ": " + r.error);
        return false;
    }
    model::io::import_file(m_map, file);   // a load (Map::Loading), not a step
    m_doc.clear();
    after_replace();
    m_dirty = true;
    update_title();
    m_canvas.fit();
    if (auto lg = log::get(log::Area::Io))
        lg->info("imported '{}': {} ideas, {} threads, {} warnings", file.string(), m_map.idea_count(),
                 m_map.thread_count(), r.warnings.size());
    if (!r.warnings.empty()) {
        std::string detail;
        const std::size_t shown = std::min<std::size_t>(r.warnings.size(), 8);
        for (std::size_t k = 0; k < shown; ++k) detail += "\u2022 " + r.warnings[k] + "\n";
        if (r.warnings.size() > shown) detail += "\u2026 and " + std::to_string(r.warnings.size() - shown) + " more.";
        show_error("Imported, with " + std::to_string(r.warnings.size()) + (r.warnings.size() == 1 ? " note" : " notes"),
                   detail);
    }
    return true;
}

// s014: where an idea's picture is copied to and read from -- the bundle, or
// for a map never saved, the unsaved-pictures folder (Save copies across).
void Shell::sync_image_root() {  // helper
    images().set_root(m_doc.empty() ? m_unsaved : m_doc);
}

std::string Shell::export_stem() const {  // helper
    std::string s = !m_doc.empty() ? m_doc.stem().string() : !m_map.title().empty() ? m_map.title() : "Untitled";
    for (char& c : s) if (c == '/' || c == '\0') c = '-';
    return s;
}

void Shell::export_to(Export what, const std::filesystem::path& file) {  // helper
    using model::io::Format;
    std::string err;
    switch (what) {
        case Export::Opml:
        case Export::Markdown:
        case Export::Csv: {
            const Format f = what == Export::Opml ? Format::Opml : what == Export::Markdown ? Format::Markdown : Format::Csv;
            if (!model::io::write_file(file, model::io::export_text(m_map, f), &err)) break;
            if (auto lg = log::get(log::Area::Io)) lg->info("exported {} -> {}", model::io::extension(f), file.string());
            return;
        }
        case Export::CanvasPng:
        case Export::CanvasSvg:
        case Export::CanvasPdf:
            err = m_canvas.export_picture(file.string(), what == Export::CanvasPng   ? CanvasView::Picture::Png
                                                         : what == Export::CanvasSvg ? CanvasView::Picture::Svg
                                                                                     : CanvasView::Picture::Pdf);
            if (err.empty()) return;
            show_error("Can't export the canvas", err);
            return;
        case Export::SpacePng:
            // The snapshot is the Space view as it stands: show it, and it is
            // taken on its next frame.
            // From another view, Space glides in when shown: let it arrive
            // (the glide is ~1 s) before the picture is taken.
            {
                const bool was = in_space();
                if (!was) show_view(View::Space);
                auto take = [this, path = file.string()] {
                    m_space.snapshot(path, 2.0, [this](bool ok, const std::string& why) {
                        if (!ok) show_error("Can't take the snapshot", why);
                    });
                };
                if (was) take();
                else Glib::signal_timeout().connect_once(take, 1600);
            }
            return;
        case Export::SpaceWebm: {
            // s013 (M9): the fly-through. Like the snapshot, Space is shown
            // and allowed to arrive first; then the view films its tour while
            // a modal progress window keeps the map still.
            const bool was = in_space();
            if (!was) show_view(View::Space);
            auto film = [this, path = file] {
                const std::string why = m_space.record(path.string(), {}, [this](bool ok, const std::string& why) {
                    // Off the timer that noticed the end, so the dialog is not
                    // destroyed from inside its own callback.
                    Glib::signal_timeout().connect_once([this, ok, why] {
                        m_recording.reset();
                        if (!ok && !why.empty()) show_error("Can't make the video", why);
                    }, 0);
                });
                if (!why.empty()) { show_error("Can't make the video", why); return; }
                m_recording = std::make_unique<RecordDialog>(*this, m_space, path.filename().string());
                m_recording->present();
            };
            if (was) film();
            else Glib::signal_timeout().connect_once(film, 1600);
            return;
        }
    }
    if (auto lg = log::get(log::Area::Io)) lg->error("export '{}': {}", file.string(), err);
    show_error("Can't export the map", err);
}

// Unsaved changes? Ask: Save / Don't Save / Cancel. `then` runs once it is
// safe (saved, or the user chose to lose them).
void Shell::confirm_discard(std::function<void()> then) {  // helper
    if (!m_dirty) { then(); return; }
    auto dialog = Gtk::AlertDialog::create("Save changes to “" +
        (m_doc.empty() ? std::string("Untitled") : m_doc.stem().string()) + "”?");
    dialog->set_detail("Your changes will be lost if you don't save them.");
    dialog->set_buttons({"Cancel", "Don't Save", "Save"});
    dialog->set_cancel_button(0);
    dialog->set_default_button(2);
    dialog->set_modal(true);
    dialog->choose(*this, [this, dialog, then](const Glib::RefPtr<Gio::AsyncResult>& result) {
        int answer = 0;
        try { answer = dialog->choose_finish(result); } catch (const Glib::Error&) { answer = 0; }
        if (answer == 1) { m_dirty = false; then(); return; }
        if (answer != 2) return;
        if (!m_doc.empty()) { if (save_to(m_doc)) then(); return; }
        // Never saved: Save As first; carry on only if it saved.
        auto save = Gtk::FileDialog::create();
        save->set_title("Save the map as");
        save->set_modal(true);
        save->set_initial_name("Untitled" + std::string(model::io::kBundleExt));
        save->save(*this, [this, save, then](const Glib::RefPtr<Gio::AsyncResult>& res) {
            try {
                auto file = save->save_finish(res);
                if (file && !file->get_path().empty() && save_to(model::io::with_ext(file->get_path()))) then();
            } catch (const Glib::Error&) {}
        });
    });
}

void Shell::show_error(const std::string& heading, const std::string& detail) {  // helper
    auto dialog = Gtk::AlertDialog::create(heading);
    dialog->set_detail(detail);
    dialog->set_modal(true);
    dialog->show(*this);
}

// s016: File > Close Map leaves no map: the welcome page covers the views and
// the verbs that need a map grey out. Anything that puts a map on screen goes
// through after_replace, which ends it.
void Shell::set_closed(bool closed) {  // helper
    m_closed = closed;
    m_welcome.set_visible(closed);
    for (const char* name : {"save", "save-as", "close-map", "export-opml", "export-markdown", "export-csv",
                             "export-canvas-png", "export-canvas-svg", "export-canvas-pdf",
                             "export-space-png", "export-space-webm", "fit", "tidy", "jump"})
        if (auto a = std::dynamic_pointer_cast<Gio::SimpleAction>(lookup_action(name))) a->set_enabled(!closed);
    m_view_switch.set_sensitive(!closed);
    m_filter.set_sensitive(!closed);
    if (closed) {
        m_drawers.close();
        apply_drawers();
        m_welcome.focus_first();
    }
    update_title();
}

// "• Novel — Noodle": the bundle's name, a dot while there are unsaved steps.
void Shell::update_title() {  // helper
    // s005: a map that was never saved goes by its own title (the example),
    // else "Untitled".
    if (m_closed) { set_title("Noodle"); return; }   // s016: no map open
    const std::string name = !m_doc.empty()        ? m_doc.stem().string()
                           : !m_map.title().empty() ? m_map.title()
                                                    : std::string("Untitled");
    set_title((m_dirty ? "\u2022 " : "") + name + " \u2014 Noodle");
}

// Undo / Redo say what they would do, and grey when there is nothing: the
// actions (so buttons and menu items follow), the button tooltips, and the
// menu's labels -- "Undo Delete “Jade”" names the step before you take it.
void Shell::update_undo_ui() {  // helper
    if (m_act_undo) m_act_undo->set_enabled(m_journal.can_undo());
    if (m_act_redo) m_act_redo->set_enabled(m_journal.can_redo());
    const std::string u = m_journal.undo_label(), r = m_journal.redo_label();
    m_undo_button.set_tooltip_text(u.empty() ? "Nothing to undo" : "Undo " + u + "  (Ctrl+Z)");
    m_redo_button.set_tooltip_text(r.empty() ? "Nothing to redo" : "Redo " + r + "  (Ctrl+Shift+Z)");
    if (m_edit_menu) {
        m_edit_menu->remove_all();
        m_edit_menu->append(u.empty() ? "Undo" : "Undo " + u, "win.undo");
        m_edit_menu->append(r.empty() ? "Redo" : "Redo " + r, "win.redo");
    }
}

// Is the keyboard in something that types? Then Ctrl+Z is that box's own,
// whether or not it had anything to undo.
bool Shell::focus_is_text() const {  // helper
    for (const Gtk::Widget* w = get_focus(); w; w = w->get_parent())
        if (dynamic_cast<const Gtk::TextView*>(w) || dynamic_cast<const Gtk::Editable*>(w)) return true;
    return false;
}

// Paint the drawers from m_drawers -- the one place a revealer is told to
// move. A report drawer reads its data as it opens; on close the keyboard goes
// back to the content (a closed drawer must not keep it).
void Shell::apply_drawers() {  // helper: revealers + scrim from m_drawers
    using Side = core::Drawers::Side;
    if (m_drawers.is_open(Side::Right)) refresh_right_drawer();
    m_left_drawer.set_reveal_child(m_drawers.is_open(Side::Left));
    m_right_drawer.set_reveal_child(m_drawers.is_open(Side::Right));
    m_scrim.set_visible(m_drawers.scrim());
    if (!m_drawers.scrim()) view_focus();
    if (auto lg = log::get(log::Area::Shell))
        lg->info("drawers: {}", m_drawers.is_open(Side::Left)  ? "left open"
                              : m_drawers.is_open(Side::Right) ? "right open" : "closed");
}

void Shell::refresh_right_drawer() {  // helper: the report drawer refreshes on open
    m_right_report.set_markup(
        "Read each time it opens, not kept live.\n\n"
        "Ideas: <b>" + std::to_string(m_map.idea_count()) + "</b>   Threads: <b>" +
        std::to_string(m_map.thread_count()) + "</b>\n"
        "Recent maps: <b>" + std::to_string(m_recents.size()) + "</b>\n\n"
        "Later: the map's stats (cores, deepest shell, orphans).");
}

// ─────────────────────────────────────────────────────────────────────────────
// s006 -- Canvas <-> Space. One map, two views (R5.1): the stack shows one,
// its toolbar floats, the header's toggles agree. The selection travels with
// you (as store keys, the journal's own form); each view keeps its camera.
// ─────────────────────────────────────────────────────────────────────────────
void Shell::show_view(View v) {  // helper
    static const char* const kNames[] = {"canvas", "space", "outline", "board"};
    if (v != m_view) {
        const auto keys = view_selection();
        m_view = v;
        m_outline.set_active(v == View::Outline);   // s011: a hidden list does not rebuild
        m_board.set_active(v == View::Board);
        view_apply(keys);
        m_views.set_visible_child(kNames[int(v)]);
        m_toolbar.set_visible(v == View::Canvas);
        m_space_toolbar.set_visible(v == View::Space);
        m_space_crumbs.set_active(v == View::Space);
        m_space_nav.set_visible(v == View::Space);       // s009
        sync_filter();
        if (auto lg = log::get(log::Area::Shell)) lg->info("view: {}", kNames[int(v)]);
    }
    m_switching = true;
    (v == View::Space ? m_view_space : v == View::Outline ? m_view_outline : v == View::Board ? m_view_board : m_view_canvas)
        .set_active(true);
    m_switching = false;
    view_focus();
}

IdeaListView* Shell::list_view() const {  // helper
    if (m_view == View::Outline) return const_cast<OutlineView*>(&m_outline);
    if (m_view == View::Board) return const_cast<BoardView*>(&m_board);
    return nullptr;
}

std::vector<std::string> Shell::view_selection() const {  // helper
    if (auto* l = list_view()) return l->selection_keys();
    return in_space() ? m_space.selection_keys() : m_canvas.selection_keys();
}

void Shell::view_apply(const std::vector<std::string>& keys) {  // helper
    if (auto* l = list_view()) l->apply_keys(keys);
    else if (in_space()) m_space.apply_keys(keys);
    else m_canvas.apply_keys(keys);
}

void Shell::view_focus() {  // helper
    if (auto* l = list_view()) l->grab_list_focus();
    else if (in_space()) m_space.grab_focus();
    else m_canvas.grab_focus();
}

// s011 (M7): the filter button edits the SHOWN view's filter. Space's view id
// follows its mode (Sphere and Rings keep their own, as their cameras do).
void Shell::sync_filter() {  // helper
    switch (m_view) {
        case View::Canvas:  m_filter.set_view(model::views::kCanvas, "canvas"); break;
        case View::Space:
            m_filter.set_view(model::space::view_of(m_space.mode()),
                              m_space.mode() == model::space::Mode::Rings ? "rings" : "sphere");
            break;
        case View::Outline: m_filter.set_view(model::views::kOutline, "outline"); break;
        case View::Board:   m_filter.set_view(model::views::kBoard, "board"); break;
    }
}

// A filter is not a write through the journal (model.md: navigation-like), so
// the map's on_change does not fire: tell every view, as a write would.
void Shell::filter_changed() {  // helper
    m_canvas.map_changed();
    m_space.map_changed();
    m_outline.map_changed();
    m_board.map_changed();
    m_filter.sync();
}

// Enter in the Outline / Board: that idea becomes the focus everywhere -- the
// same navigation as Space's Enter (not a step). The Space view owns the
// wormhole, so it makes the change; the rest re-read.
void Shell::refocus_from_list(const model::Uuid& id) {  // helper
    if (id.empty() || id == m_map.focus()) return;
    m_space.refocus(id);
    m_canvas.map_changed();
    m_outline.map_changed();
    m_board.map_changed();
    if (auto lg = log::get(log::Area::Shell)) lg->info("focus from the list: {}", id);
}

}  // namespace noodle
