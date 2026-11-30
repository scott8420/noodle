#include "Shell.hpp"
#include "ImageStore.hpp"
#include "model/io/Bundle.hpp"

#include <unistd.h>
#include "Log.hpp"
#include "core/Recents.hpp"
#include "model/io/Bundle.hpp"

#include <giomm/simpleactiongroup.h>
#include <gtkmm/eventcontrollerkey.h>
#include <glibmm/variant.h>

#include <filesystem>

// Shell_bindings.cpp -- BINDINGS. What's wired to what: the win.* actions, the
// parameterised recents action group, and (where a keystroke must survive focus)
// accelerators. No slot bodies here -- those are handlers; this file only wires.

namespace noodle {

void Shell::bind_actions() {  // bindings: actions + recents group
    // Plain win.* actions -> handler bodies (Shell_handlers.cpp).
    add_action("new",           sigc::mem_fun(*this, &Shell::on_new));
    add_action("open",          sigc::mem_fun(*this, &Shell::on_open));
    add_action("save",          sigc::mem_fun(*this, &Shell::on_save));
    add_action("save-as",       sigc::mem_fun(*this, &Shell::on_save_as));
    add_action("close-map",     sigc::mem_fun(*this, &Shell::on_close_map));   // s016
    add_action("tidy",          sigc::mem_fun(*this, &Shell::on_tidy));
    add_action("open-example",  sigc::mem_fun(*this, &Shell::on_open_example));
    // s012 (M8): File > Import, File > Export.
    add_action("import",            sigc::mem_fun(*this, &Shell::on_import));
    add_action("export-opml",       [this] { on_export(Export::Opml); });
    add_action("export-markdown",   [this] { on_export(Export::Markdown); });
    add_action("export-csv",        [this] { on_export(Export::Csv); });
    add_action("export-canvas-png", [this] { on_export(Export::CanvasPng); });
    add_action("export-canvas-svg", [this] { on_export(Export::CanvasSvg); });
    add_action("export-canvas-pdf", [this] { on_export(Export::CanvasPdf); });
    add_action("export-space-png",  [this] { on_export(Export::SpacePng); });
    add_action("export-space-webm", [this] { on_export(Export::SpaceWebm); });   // s013 (M9)
    add_action("fit",           [this] {
        if (m_view == View::Space) m_space.fit();
        else if (m_view == View::Canvas) m_canvas.fit();
    });
    add_action("view-canvas",   [this] { show_view(View::Canvas); });   // s006
    add_action("view-space",    [this] { show_view(View::Space); });
    add_action("view-outline",  [this] { show_view(View::Outline); });  // s011
    add_action("view-board",    [this] { show_view(View::Board); });
    // s009: jump to an idea by name -- Space only (wherever the keyboard is).
    add_action("jump",          [this] { if (in_space()) m_space.open_jump(); });
    add_action("dump-registry", sigc::mem_fun(*this, &Shell::on_dump_registry));
    add_action("about",         sigc::mem_fun(*this, &Shell::on_about));
    add_action("shortcuts",     sigc::mem_fun(*this, &Shell::on_shortcuts));
    add_action("quit",          [this]() { close(); });
    add_action("toggle-left-drawer",  sigc::mem_fun(*this, &Shell::on_toggle_left_drawer));
    add_action("toggle-right-drawer", sigc::mem_fun(*this, &Shell::on_toggle_right_drawer));

    // Recents: a "recents" action group with a PARAMETERISED open verb --
    // recents.open(<path>) carries each entry's path as its target, so one
    // action serves every menu row (CANON/Curvz: the proven parameterised-action
    // shape). clear is held so rebuild_recents_menu can grey it when empty.
    auto group = Gio::SimpleActionGroup::create();
    group->add_action_with_parameter(
        "open", Glib::Variant<Glib::ustring>::variant_type(),
        [this](const Glib::VariantBase& param) {
            const std::string p =
                Glib::VariantBase::cast_dynamic<Glib::Variant<Glib::ustring>>(param).get();
            on_recent_open(p);
        });
    m_recents_clear = Gio::SimpleAction::create("clear");
    m_recents_clear->signal_activate().connect(
        [this](const Glib::VariantBase&) { on_recent_clear(); });
    group->add_action(m_recents_clear);
    insert_action_group("recents", group);

    // Now that the group exists, load the persisted list (prunes stale
    // folders), keeping only what is still a map.
    m_recents = core::load_recents(m_recents_file);
    std::erase_if(m_recents, [](const std::string& p) { return !model::io::is_bundle(p); });

    // ── the map's undo (s046 journal, s002 model, s003 canvas) ──────────────
    m_act_undo = add_action("undo", sigc::mem_fun(*this, &Shell::on_undo));
    m_act_redo = add_action("redo", sigc::mem_fun(*this, &Shell::on_redo));

    // The model <-> journal <-> canvas wiring. The map asks the journal whether
    // the door is open (the one-door guard); the journal reads the selection
    // from the canvas (as store keys) and tells the UI when Undo / Redo
    // change; every write redraws the canvas. A journal change after the last
    // save is what "unsaved" means.
    m_map.set_door([this] { return m_journal.open(); });
    m_map.set_on_change([this] {
        m_canvas.map_changed();
        m_space.map_changed();
        m_outline.map_changed();   // s011: coalesced, and only while shown
        m_board.map_changed();
        m_space_crumbs.set_active(in_space());
    });
    m_journal.set_selection_source([this] { return view_selection(); });
    // s006: a new focus in Space (navigation, not a step) re-forms the canvas too.
    m_space.signal_focus_changed().connect([this] { m_canvas.map_changed(); m_outline.map_changed(); m_board.map_changed(); });
    // s011: Sphere <-> Rings is a different view id, so a different filter.
    m_space.signal_mode_changed().connect([this] { sync_filter(); });
    m_filter.signal_changed().connect([this] { filter_changed(); });
    for (IdeaListView* l : {static_cast<IdeaListView*>(&m_outline), static_cast<IdeaListView*>(&m_board)}) {
        l->signal_refocus().connect([this](model::Uuid id) { refocus_from_list(id); });
        l->signal_show_all().connect([this, l] { m_map.view_mut(l->view_id()).filter = {}; filter_changed(); });
    }
    m_board.set_bundle_source([] { return images().root(); });   // s014: the unsaved map's pictures too
    m_journal.set_on_change([this] {
        update_undo_ui();
        if (m_journal.size() > 0 && !m_dirty) { m_dirty = true; update_title(); }
    });
    m_unsaved = model::io::unsaved_dir(static_cast<long>(::getpid()));   // s014
    load_starter();

    // ── Ctrl+Z from ANYWHERE but a text box ─────────────────────────────────
    // NOT an accelerator: a set_accels_for_action chord fires before the
    // focused widget, so it would take Ctrl+Z away from every Entry and
    // TextView (jot s016c met that with Ctrl+Delete). Instead the WINDOW
    // hears it in the BUBBLE phase -- only keys nothing else took -- and lets
    // a text box keep its own even when it had nothing to undo. Binding undo
    // to one widget's focus is the other trap: after a menu closes, or the
    // focused row is rebuilt away, the keyboard is nowhere and Ctrl+Z is dead
    // (jot s046a: "undo a delete" did nothing). The registry carries these as
    // doc-only rows for that reason.
    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect(
        [this](guint keyval, guint, Gdk::ModifierType state) {
            const auto mods = state & (Gdk::ModifierType::CONTROL_MASK |
                                       Gdk::ModifierType::SHIFT_MASK |
                                       Gdk::ModifierType::ALT_MASK);
            const auto CTRL  = Gdk::ModifierType::CONTROL_MASK;
            const auto SHIFT = Gdk::ModifierType::SHIFT_MASK;
            const char* act = nullptr;
            if ((keyval == GDK_KEY_z || keyval == GDK_KEY_Z) && mods == CTRL)               act = "win.undo";
            else if ((keyval == GDK_KEY_z || keyval == GDK_KEY_Z) && mods == (CTRL | SHIFT)) act = "win.redo";
            else if ((keyval == GDK_KEY_y || keyval == GDK_KEY_Y) && mods == CTRL)          act = "win.redo";
            // Esc closes an open drawer -- and ONLY when one is open, so Esc is
            // never taken from anything else (a popover, an entry) otherwise.
            if (keyval == GDK_KEY_Escape && mods == Gdk::ModifierType{} && m_drawers.scrim()) {
                on_close_drawers();
                return true;
            }
            if (!act || focus_is_text()) return false;
            if (auto lg = log::get(log::Area::Shell)) lg->info("window key -> {}", act);
            activate_action(act);   // the FULL name: "undo" alone would do nothing
            return true;
        }, false);
    add_controller(keys);
    update_undo_ui();
}

}  // namespace noodle
