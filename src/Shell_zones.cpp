#include "Shell.hpp"
#include "Log.hpp"

#include <gtkmm/headerbar.h>
#include <gtkmm/label.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/gestureclick.h>
#include <gtkmm/gesturedrag.h>
#include <gtkmm/eventcontrollerfocus.h>
#include <gtkmm/stringlist.h>

#include <vector>

// Shell_zones.cpp -- ZONES. Construction of the named regions: the window frame
// and header, the sidebar+stack body, the pattern pages, and the menu model.

namespace noodle {

void Shell::build_shell() {  // zone: window, header, canvas + drawers
    set_default_size(1100, 720);

    auto header = Gtk::make_managed<Gtk::HeaderBar>();

    // Brand logo at the start: a frameless button whose icon is a symbolic
    // resource resolved from the compiled-in bundle (App registers it), so this
    // one button exercises the resource pipeline. Click opens the About window
    // (the dialog-lifetime exemplar).
    m_logo_button.set_icon_name("noodle-logo-symbolic");
    m_logo_button.set_has_frame(false);
    m_logo_button.set_tooltip_text("About Noodle");
    m_logo_button.set_action_name("win.about");
    header->pack_start(m_logo_button);

    // Undo / Redo live in the header (s003): the Ideas page that held them is
    // gone. update_undo_ui() names the step in their tooltips.
    m_undo_button.set_icon_name("edit-undo-symbolic");
    m_undo_button.set_action_name("win.undo");
    m_redo_button.set_icon_name("edit-redo-symbolic");
    m_redo_button.set_action_name("win.redo");
    header->pack_start(m_undo_button);
    header->pack_start(m_redo_button);

    m_menu_button.set_icon_name("open-menu-symbolic");
    m_menu_button.set_menu_model(build_menu());
    header->pack_end(m_menu_button);

    // s006: the view switch -- two linked toggles, GNOME's segmented look.
    // Ctrl+1 / Ctrl+2 and View > Canvas / Space do the same (win.view-*).
    m_view_switch.add_css_class("linked");
    m_view_canvas.set_label("Canvas");
    m_view_canvas.set_tooltip_text("The canvas -- 2D, where you edit  (Ctrl+1)");
    m_view_space.set_label("Space");
    m_view_space.set_tooltip_text("Space -- the map in 3D around its focus  (Ctrl+2)");
    m_view_space.set_group(m_view_canvas);
    // s011 (M7): the Outline and the Board join the switch.
    m_view_outline.set_label("Outline");
    m_view_outline.set_tooltip_text("Outline -- the map as a list, read out from its focus  (Ctrl+3)");
    m_view_outline.set_group(m_view_canvas);
    m_view_board.set_label("Board");
    m_view_board.set_tooltip_text("Board -- every idea as a card, its image if it has one  (Ctrl+4)");
    m_view_board.set_group(m_view_canvas);
    m_view_canvas.set_active(true);
    const auto wire = [this](widgets::ToggleButton& b, View v) {
        b.signal_toggled().connect([this, &b, v] { if (!m_switching && b.get_active()) show_view(v); });
    };
    wire(m_view_canvas, View::Canvas);
    wire(m_view_space, View::Space);
    wire(m_view_outline, View::Outline);
    wire(m_view_board, View::Board);
    m_view_switch.append(m_view_canvas);
    m_view_switch.append(m_view_space);
    m_view_switch.append(m_view_outline);
    m_view_switch.append(m_view_board);
    header->pack_end(m_view_switch);
    // s011: the filter, beside the switch it follows.
    m_filter.set_view(model::views::kCanvas, "canvas");
    header->pack_end(m_filter);
    set_titlebar(*header);

    // s003: no sidebar, no demo pages -- the canvas is the whole window
    // (ARCHITECTURE decision 1: plain shell chrome, the view is the show).
    build_drawers();          // the canvas becomes the overlay's base
    set_child(m_overlay);
}

// ─────────────────────────────────────────────────────────────────────────────
// The edge drawers. The content (here the stack) is the overlay's BASE; the
// drawer parts float on top, so opening one never reshuffles what is under it.
// Left teaches (the canvas's gestures), right reports (the map's counts). Only one opens at a time; core::Drawers owns that rule and
// apply_drawers paints it. Stacking order, bottom -> top: scrim, tabs,
// revealers -- an open drawer covers its own tab, and the scrim catches a
// click anywhere else.
// ─────────────────────────────────────────────────────────────────────────────
void Shell::build_drawers() {  // zone: overlay + two edge drawers, tabs, scrim
    // s006: the base is a stack -- the canvas and the 3D space, one shown.
    m_views.add(m_canvas, "canvas");
    m_views.add(m_space, "space");
    m_views.add(m_outline, "outline");   // s011 (M7)
    m_views.add(m_board, "board");
    m_views.set_transition_type(Gtk::StackTransitionType::CROSSFADE);
    m_views.set_transition_duration(180);
    m_views.set_visible_child("canvas");
    m_overlay.set_child(m_views);
    // Fit keeps the map clear of the toolbar (s005 backlog).
    m_canvas.set_left_inset([this] {
        return m_toolbar.get_visible() ? m_toolbar.get_margin_start() + m_toolbar.get_width() + 12 : 0;
    });
    m_overlay.set_hexpand(true);
    m_overlay.set_vexpand(true);

    // Left: the hints drawer -- how to work the canvas.
    m_left_panel.add_css_class("background");   // opaque, from the theme
    m_left_panel.add_css_class("drawer-panel");
    m_left_panel.add_css_class("left");
    m_left_panel.set_size_request(280, -1);
    {
        auto title = Gtk::make_managed<Gtk::Label>("Hints");
        title->set_xalign(0.0f);
        title->add_css_class("title-4");
        auto body = Gtk::make_managed<Gtk::Label>();
        body->set_wrap(true);
        body->set_xalign(0.0f);
        body->set_yalign(0.0f);
        body->set_vexpand(true);
        body->set_markup(
            "<b>Double-click</b> empty canvas: a new idea. On a container: a new idea "
            "inside it. On an idea: edit its title, kind and notes.\n\n"
            "<b>Tab</b>: a new idea off the selected one, its kind guessed from how far "
            "it is from a core.\n\n"
            "<b>Drag</b> an idea to move it; drop it on a container to put it inside, "
            "outside to take it out. <b>Shift+drag</b> from one idea to another: a "
            "thread. <b>L</b> threads two selected ideas.\n\n"
            "Click a thread, then <b>+</b> / <b>-</b> for its weight.\n\n"
            "<b>Right-drag</b> or scroll to pan; <b>Ctrl+scroll</b> to zoom; "
            "<b>Home</b> fits the map.\n\n"
            "The <b>toolbar</b> on the left: select, band select, pan, thread, then "
            "shapes -- pick one and click the canvas to place it -- then zoom, fit, tidy. "
            "Keys: <b>V B H T</b>, <b>1</b>-<b>5</b>; <b>Esc</b> goes back to select.\n\n"
            "<b>Space</b> (top right, or <b>Ctrl+2</b>): the map in 3D around its focus. "
            "Drag to orbit, right-drag to pan, scroll to come closer; double-click an idea "
            "to bring it to the centre; double-click a container to fly inside it, "
            "<b>Backspace</b> to come back out. The toolbar switches Sphere and Rings. "
            "<b>Tab</b> grows a new idea off the selected one, <b>F2</b> edits it, and "
            "the hint card works here too. "
            "Bottom right: the <b>XYZ gizmo</b> (click an axis to look along it), where you "
            "are, and a pad. <b>Arrows</b> hop to the nearest idea, <b>A</b> anchors on the "
            "selected one, <b>Ctrl+F</b> jumps to an idea by name, <b>F</b> flies "
            "(W A S D, Q / E, drag to look). "
            "<b>Ctrl+1</b> is back to the canvas.\n\n"
            "<b>Outline</b> (<b>Ctrl+3</b>): the map as a list, read out from its focus, "
            "a container's members first under it. <b>Board</b> (<b>Ctrl+4</b>): every "
            "idea as a card, its image if it has one. In both: double-click or <b>F2</b> "
            "edits, <b>Enter</b> makes an idea the focus, <b>Tab</b> / <b>N</b> add, "
            "<b>Delete</b> deletes. The <b>funnel</b> in the header filters the shown "
            "view by kind (cores only, no embellishments, ...); each view keeps its own.\n\n"
            "File \u203a <b>Open Example</b> \u203a HSV Colour Model shows every kind, "
            "weights and containers.\n\n"
                        "Rest the pointer on an idea for its hint card.\n\n"
            "Every change undoes with <b>Ctrl+Z</b>. All keys: <b>Ctrl+?</b>");
        m_left_panel.append(*title);
        m_left_panel.append(*body);
    }
    m_left_drawer.set_child(m_left_panel);
    m_left_drawer.set_transition_type(Gtk::RevealerTransitionType::SLIDE_RIGHT);
    m_left_drawer.set_transition_duration(240);
    m_left_drawer.set_halign(Gtk::Align::START);
    m_left_drawer.set_valign(Gtk::Align::FILL);
    m_left_drawer.set_reveal_child(false);

    // Right: the report drawer. It refreshes each time it opens
    // (refresh_right_drawer) -- the report is read on demand, not kept live.
    m_right_panel.add_css_class("background");
    m_right_panel.add_css_class("drawer-panel");
    m_right_panel.add_css_class("right");
    m_right_panel.set_size_request(260, -1);
    {
        auto title = Gtk::make_managed<Gtk::Label>("Report");
        title->set_xalign(0.0f);
        title->add_css_class("title-4");
        m_right_report.set_wrap(true);
        m_right_report.set_xalign(0.0f);
        m_right_report.set_yalign(0.0f);
        m_right_report.set_vexpand(true);
        m_right_panel.append(*title);
        m_right_panel.append(m_right_report);
    }
    m_right_drawer.set_child(m_right_panel);
    m_right_drawer.set_transition_type(Gtk::RevealerTransitionType::SLIDE_LEFT);
    m_right_drawer.set_transition_duration(240);
    m_right_drawer.set_halign(Gtk::Align::END);
    m_right_drawer.set_valign(Gtk::Align::FILL);
    m_right_drawer.set_reveal_child(false);

    // The scrim: transparent, full size, shown only while a drawer is open.
    m_scrim.add_css_class("drawer-scrim");
    m_scrim.set_hexpand(true);
    m_scrim.set_vexpand(true);
    m_scrim.set_visible(false);
    {
        auto click = Gtk::GestureClick::create();
        click->signal_released().connect([this](int, double, double) { on_close_drawers(); });
        m_scrim.add_controller(click);
    }

    // The tabs: plain buttons; their invisible-until-hover look is pure CSS.
    m_left_tab.set_label("\u203A");    // ›
    m_left_tab.add_css_class("drawer-tab");
    m_left_tab.set_halign(Gtk::Align::START);
    m_left_tab.set_valign(Gtk::Align::CENTER);
    m_left_tab.set_tooltip_text("Hints (F9)");
    m_left_tab.set_action_name("win.toggle-left-drawer");

    m_right_tab.set_label("\u2039");   // ‹
    m_right_tab.add_css_class("drawer-tab-right");
    m_right_tab.set_halign(Gtk::Align::END);
    m_right_tab.set_valign(Gtk::Align::CENTER);
    m_right_tab.set_tooltip_text("Report (Shift+F9)");
    m_right_tab.set_action_name("win.toggle-right-drawer");

    m_overlay.add_overlay(m_scrim);
    m_overlay.add_overlay(m_left_tab);
    m_overlay.add_overlay(m_right_tab);
    m_overlay.add_overlay(m_toolbar);      // s005: under the drawers, so an open drawer covers it
    m_overlay.add_overlay(m_space_toolbar);   // s006: shown instead of the canvas's in Space
    m_space_toolbar.set_visible(false);
    m_overlay.add_overlay(m_space_crumbs);    // s007: the breadcrumb, only inside a container
    m_space_crumbs.set_active(false);
    m_overlay.add_overlay(m_space_nav);       // s009: gizmo + readout + hop pad, only in Space
    m_space_nav.set_visible(false);
    // s016: the welcome page -- over the views and their toolbars, under the
    // drawers. Hidden until File > Close Map.
    m_overlay.add_overlay(m_welcome);
    m_welcome.set_visible(false);
    m_welcome.on_new     = [this] { activate_action("win.new"); };
    m_welcome.on_open    = [this] { activate_action("win.open"); };
    m_welcome.on_example = [this] { activate_action("win.open-example"); };
    m_welcome.on_recent  = [this](const std::string& p) { on_recent_open(p); };
    m_overlay.add_overlay(m_left_drawer);
    m_overlay.add_overlay(m_right_drawer);
}

Glib::RefPtr<Gio::Menu> Shell::build_menu() {  // zone: hamburger model
    auto menu = Gio::Menu::create();

    auto file = Gio::Menu::create();
    file->append("New Map", "win.new");
    file->append("Open\u2026", "win.open");
    m_recents_menu = Gio::Menu::create();
    file->append_submenu("Open Recent", m_recents_menu);
    // s005: the shipped example, read out of the binary (model::examples).
    auto examples = Gio::Menu::create();
    examples->append("HSV Colour Model", "win.open-example");
    file->append_submenu("Open Example", examples);
    file->append("Save", "win.save");
    file->append("Save As\u2026", "win.save-as");
    file->append("Close Map", "win.close-map");   // s016
    // s012 (M8): files from other programs in, and out.
    file->append("Import\u2026", "win.import");
    auto exports = Gio::Menu::create();
    auto outline = Gio::Menu::create();
    outline->append("Outline (OPML)\u2026", "win.export-opml");
    outline->append("Outline (Markdown)\u2026", "win.export-markdown");
    outline->append("Spreadsheet (CSV)\u2026", "win.export-csv");
    exports->append_section(outline);
    auto pictures = Gio::Menu::create();
    pictures->append("Canvas Picture (PNG)\u2026", "win.export-canvas-png");
    pictures->append("Canvas Picture (SVG)\u2026", "win.export-canvas-svg");
    pictures->append("Canvas Picture (PDF)\u2026", "win.export-canvas-pdf");
    pictures->append("Space Snapshot (PNG)\u2026", "win.export-space-png");
    pictures->append("Space Fly-through (WebM)\u2026", "win.export-space-webm");   // s013 (M9)
    exports->append_section(pictures);
    file->append_submenu("Export", exports);
    menu->append_section(file);

    // s046: Undo / Redo, re-labelled live ("Undo Delete “Red”") and greyed
    // when there is nothing to do -- update_undo_ui() owns this section.
    m_edit_menu = Gio::Menu::create();
    m_edit_menu->append("Undo", "win.undo");
    m_edit_menu->append("Redo", "win.redo");
    menu->append_section(m_edit_menu);

    auto view = Gio::Menu::create();
    view->append("Canvas", "win.view-canvas");   // s006
    view->append("Space", "win.view-space");
    view->append("Outline", "win.view-outline");   // s011
    view->append("Board", "win.view-board");
    view->append("Fit Map", "win.fit");
    view->append("Tidy", "win.tidy");   // s008: the canvas tidies; Space settles
    view->append("Hints drawer", "win.toggle-left-drawer");
    view->append("Report drawer", "win.toggle-right-drawer");
    menu->append_section(view);

    auto diag = Gio::Menu::create();
    diag->append("Dump registry", "win.dump-registry");
    menu->append_section(diag);

    auto app = Gio::Menu::create();
    app->append("Keyboard Shortcuts", "win.shortcuts");
    app->append("About Noodle", "win.about");
    app->append("Quit", "win.quit");
    menu->append_section(app);
    return menu;
}

}  // namespace noodle
