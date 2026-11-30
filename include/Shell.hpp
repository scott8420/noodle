#pragma once
#include "widgets/Widgets.hpp"
#include "model/Map.hpp"     // s002 (M1): the map + its undo journal
#include "core/Drawers.hpp"  // the edge-drawer stone: which one is open
#include "CanvasView.hpp"    // s003 (M2): the canvas
#include "CanvasToolbar.hpp" // s005: the tool strip on it
#include "SpaceView.hpp"     // s006 (M4): the 3D view
#include "SpaceToolbar.hpp"  // s006: its tool strip
#include "SpaceCrumbs.hpp"   // s007 (M5): its breadcrumb
#include "SpaceNav.hpp"      // s009: gizmo + where-you-are + hop pad
#include "OutlineView.hpp"   // s011 (M7): the outline
#include "BoardView.hpp"     // s011 (M7): the board
#include "FilterButton.hpp"  // s011 (M7): the header's filter
#include "RecordDialog.hpp"  // s013 (M9): the fly-through's progress
#include "WelcomePage.hpp"   // s016: no map open (File > Close Map)

#include <gtkmm/applicationwindow.h>
#include <giomm/menu.h>
#include <giomm/simpleaction.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// Shell -- the app window, AND the split-class exemplar.
//
// This class is split across multiple TUs by CATEGORY OF CODE, not by feature
// (CANON: "vocabulary first, file layout second" + "the header is the index").
// The split costs ~nothing while the parts are small; retrofitting it after a
// class grows to thousands of lines is a multi-session migration, so the
// structure is installed on day one. The header below IS the index -- every
// method carries a trailing `// category: ...` tag naming the file its body
// lives in. Read the tag, open that file.
//
// Vocabulary
// ----------
//   Zones    -- construction of named regions: the window frame, header,
//               sidebar+stack, the pattern pages, the menu model.
//               File: src/Shell_zones.cpp
//   Bindings -- what's wired to what: Gio actions, the recents action group,
//               accelerators.  File: src/Shell_bindings.cpp
//   Handlers -- slot bodies (on_*): what a user action actually does.
//               File: src/Shell_handlers.cpp
//   Helpers  -- reusable sync/orchestration called from zones/bindings/handlers.
//               File: src/Shell_helpers.cpp
//   Glue     -- what stays in Shell.cpp: the ctor + build_ui() (the ordered
//               construct -> name/register -> bind pass).
//
// Finding things
// --------------
//   "Where is the window built?"        -> Shell_zones.cpp    (build_shell)
//   "Where are actions registered?"     -> Shell_bindings.cpp (bind_actions)
//   "What does 'Dump registry' do?"     -> Shell_handlers.cpp (on_dump_registry)
//   "Where does the recents list sync?" -> Shell_helpers.cpp  (note_recent / rebuild_*)
//   "Where are the drawers built?"     -> Shell_zones.cpp    (build_drawers)
//   "What opens / closes a drawer?"    -> Shell_handlers.cpp (on_toggle_*_drawer)
//                                          + Shell_helpers.cpp (apply_drawers)
//   "Where is the canvas?"              -> CanvasView.hpp (its own split class);
//                                          placed in Shell_zones.cpp (build_shell)
//   "Where are Import / Export?"        -> Shell_handlers.cpp (on_import / on_export)
//                                          + Shell_helpers.cpp (import_from / export_to);
//                                          the formats are model/io/Interchange.hpp
//   "What do New / Open / Save do?"     -> Shell_handlers.cpp (on_new / on_open / on_save*)
//                                          + Shell_helpers.cpp (open_bundle / save_to / confirm_discard)
//   "Where is the 3D view?"            -> SpaceView.hpp (its own split class);
//                                          the switch is Shell_helpers.cpp (show_view)
//   "Where are the Outline / Board?"    -> IdeaListView.hpp (their shared half),
//                                          OutlineView.hpp, BoardView.hpp
//   "Where is the filter?"             -> FilterButton.hpp; Shell_helpers.cpp (sync_filter)
//   "Where does Ctrl+Z go?"             -> Shell_bindings.cpp (the window's undo keys)
//                                          + Shell_handlers.cpp (on_undo / on_redo)
// ─────────────────────────────────────────────────────────────────────────────
namespace noodle {

class AboutWindow;
class ShortcutsDialog;

class Shell : public Gtk::ApplicationWindow {
public:
    Shell();
    ~Shell() override;

    void build_ui();                             // category: glue
    // s015: a path from outside -- the command line, Files, D-Bus Open (App::on_open).
    // A .noodle folder or a file in one (map.noodlemap); "Save changes?" first.
    void open_from_outside(const std::filesystem::path& p);   // category: handler

private:
    // ── zones ──────────────────────────────────────────────────────────────
    void build_shell();                          // category: zone: window, header, canvas + drawers
    Glib::RefPtr<Gio::Menu> build_menu();        // category: zone: hamburger model
    void build_drawers();                        // category: zone: overlay + two edge drawers, tabs, scrim

    // ── bindings ───────────────────────────────────────────────────────────
    void bind_actions();                         // category: bindings: actions, recents group, map wiring, keys

    // ── handlers ───────────────────────────────────────────────────────────
    void on_recent_open(const std::string& p);   // category: handler: open a recent map (parameterised)
    void on_recent_clear();                      // category: handler: empty the recents list
    void on_dump_registry();                     // category: handler: print the live widget tree
    void on_about();                             // category: handler: open the About window (dialog-lifetime exemplar)
    void on_shortcuts();   // handler: open the keyboard reference (renders from core::shortcut_registry)
    void on_undo();                              // category: handler: Ctrl+Z / menu / button
    void on_redo();                              // category: handler: Ctrl+Shift+Z, Ctrl+Y / menu / button
    // s003 -- the file verbs. A map is a .noodle FOLDER (model/io/Bundle).
    void on_new();                               // category: handler: an empty map (asks first if unsaved)
    void on_open();                              // category: handler: pick a .noodle folder
    void on_close_map();                         // category: handler: s016 -- "Save changes?", then the welcome page
    void on_save();                              // category: handler: to its bundle, or Save As if it has none
    void on_save_as();                           // category: handler: pick a name -> <name>.noodle
    void on_open_example();                      // category: handler: File > Open Example > HSV (asks first if unsaved)
    void on_tidy();                              // category: handler: forget the canvas's hand positions (a step)
    // s012 (M8): import / export. An import is a new, unsaved map (like Open);
    // an export writes a file and changes nothing.
    enum class Export { Opml, Markdown, Csv, CanvasPng, CanvasSvg, CanvasPdf, SpacePng, SpaceWebm };
    void on_import();                            // category: handler: pick a .csv / .opml / .md (asks first if unsaved)
    void on_export(Export what);                 // category: handler: pick a name, then export_to
    bool on_close_request() override;            // category: handler: unsaved changes? ask
    // The edge-drawer stone. core::Drawers decides; apply_drawers paints.
    void on_toggle_left_drawer();                // category: handler: tab / F9 / menu
    void on_toggle_right_drawer();               // category: handler: tab / Shift+F9 / menu
    void on_close_drawers();                     // category: handler: scrim click / Esc

    // ── helpers ────────────────────────────────────────────────────────────
    void note_recent(const std::string& path);   // category: helper: push onto the list + persist
    void rebuild_recents_menu();                  // category: helper: repaint the submenu
    std::string recents_file() const;             // category: helper: the XDG path (UI-side resolution)
    void load_look_prefs();                       // category: helper: s010 -- the glow strength, applied + saved on change
    void load_starter();                          // category: helper: the Colour example (loaded, not a step)
    bool open_bundle(const std::filesystem::path& dir);   // category: helper: load, or say why not
    bool open_example();                          // category: helper: the HSV map out of the gresource (unsaved, no bundle)
    bool save_to(const std::filesystem::path& dir);       // category: helper: write, or say why not
    bool import_from(const std::filesystem::path& file);  // category: helper: s012 -- a new map from it, or say why not
    void export_to(Export what, const std::filesystem::path& file);   // category: helper: s012 -- write it, or say why not
    std::string export_stem() const;              // category: helper: s012 -- the name an export is offered
    void after_replace();                         // category: helper: a new document -- journal, canvas, title
    void set_closed(bool closed);                 // category: helper: s016 -- the welcome page + greyed verbs
    void sync_image_root();                       // category: helper: s014 -- ImageStore's root = the bundle or m_unsaved
    void confirm_discard(std::function<void()> then);     // category: helper: "Save changes?" before losing them
    void show_error(const std::string& heading, const std::string& detail);   // category: helper
    void update_title();                          // category: helper: "• Novel — Noodle"
    void update_undo_ui();                        // category: helper: Undo / Redo say what they would do, grey when nothing
    void apply_drawers();                         // category: helper: revealers + scrim from m_drawers
    void refresh_right_drawer();                  // category: helper: the report drawer refreshes on open
    bool focus_is_text() const;                   // category: helper: the keyboard is in a text box (its own Ctrl+Z)
    // s006: Canvas <-> Space. The selection travels; each view keeps its camera.
    // s011: four views. One shows; the stack, the toolbars, the header switch agree.
    enum class View { Canvas, Space, Outline, Board };
    void show_view(View v);                       // category: helper: the stack, the toolbars, the header switch
    bool in_space() const { return m_view == View::Space; }
    IdeaListView* list_view() const;              // category: helper: the Outline / Board showing, else null
    void sync_filter();                           // category: helper: the filter button follows the shown view
    void filter_changed();                        // category: helper: a filter changed -- every view re-reads
    void refocus_from_list(const model::Uuid& id);   // category: helper: Enter in the Outline / Board
    std::vector<std::string> view_selection() const;            // category: helper: the shown view's, as store keys
    void view_apply(const std::vector<std::string>& keys);      // category: helper: hand it to the shown view
    void view_focus();                            // category: helper: the keyboard to the shown view

    // Titlebar: brand logo + undo / redo (start), hamburger (end).
    widgets::Button     m_logo_button;   // frameless brand mark; opens About
    widgets::Button     m_undo_button;
    widgets::Button     m_redo_button;
    widgets::MenuButton m_menu_button;
    widgets::Box          m_view_switch;   // s006: [Canvas | Space], linked
    widgets::ToggleButton m_view_canvas, m_view_space;
    widgets::ToggleButton m_view_outline, m_view_board;   // s011

    // Recents state (core data; UI holds it + resolves the path -- the seam).
    // s003: the list is recent MAPS (.noodle folders).
    std::vector<std::string>        m_recents;
    std::string                     m_recents_file;
    std::string                     m_prefs_file;     // s010: ~/.config/noodle/prefs.json
    sigc::connection                m_prefs_save;     // s010: one write after the slider settles
    Glib::RefPtr<Gio::Menu>         m_recents_menu;   // live submenu, rebuilt in place
    Glib::RefPtr<Gio::SimpleAction> m_recents_clear;  // held to toggle enabled state

    // The map and its journal. Declaration order matters: the store, then the
    // journal that holds a reference to it, then the canvas that holds both.
    model::Map            m_map;
    model::MapJournal     m_journal{m_map};
    CanvasView            m_canvas{m_map, m_journal};
    CanvasToolbar         m_toolbar{m_canvas};   // s005: floats on the canvas (overlay)
    SpaceView             m_space{m_map, m_journal};   // s006 (M4)
    SpaceToolbar          m_space_toolbar{m_space};
    SpaceCrumbs           m_space_crumbs{m_space, m_map};   // s007 (M5): inside a container
    SpaceNav              m_space_nav{m_space, m_map};      // s009: bottom right, only in Space
    OutlineView           m_outline{m_map, m_journal};   // s011 (M7)
    BoardView             m_board{m_map, m_journal};     // s011 (M7)
    FilterButton          m_filter{m_map};               // s011 (M7): the header's funnel
    widgets::Stack        m_views;            // s006: canvas | space | outline | board, the overlay's base
    View                  m_view = View::Canvas;
    bool                  m_switching = false;   // show_view is setting the header toggles
    std::filesystem::path m_doc;               // the map's bundle; empty = never saved
    bool m_closed = false;                     // s016: File > Close Map -- no map, the welcome page up
    std::filesystem::path m_unsaved;           // s014: an unsaved map's pictures (io::unsaved_dir), emptied on replace / quit
    bool                  m_dirty = false;     // a step since the last save / open / new
    bool                  m_closing = false;   // the close-request answer was "discard" / saved
    Glib::RefPtr<Gio::Menu>         m_edit_menu;   // Undo / Redo items, re-labelled live
    Glib::RefPtr<Gio::SimpleAction> m_act_undo, m_act_redo;

    // The edge-drawer stone. The overlay's base is the canvas, so the drawers
    // slide over it and never reflow it. Stacking order (bottom -> top): scrim,
    // tabs, revealers -- an open drawer covers its tab.
    core::Drawers       m_drawers;
    widgets::Overlay    m_overlay;
    WelcomePage         m_welcome;             // s016
    widgets::Box        m_scrim;
    widgets::Button     m_left_tab, m_right_tab;
    widgets::Revealer   m_left_drawer, m_right_drawer;
    widgets::Box        m_left_panel, m_right_panel;     // the drawer contents
    widgets::Label      m_right_report;                  // refreshed each time it opens

    // The About window: a hide-on-close singleton, built lazily on first open.
    std::unique_ptr<AboutWindow>    m_about;
    std::unique_ptr<ShortcutsDialog> m_shortcuts;   // shortcut registry's GTK consumer (same lifetime stone)
    std::unique_ptr<RecordDialog>    m_recording;   // s013: up while a fly-through is filmed
};

}  // namespace noodle
