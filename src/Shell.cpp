#include "Shell.hpp"
#include "AboutWindow.hpp"      // complete type for ~unique_ptr<AboutWindow> in ~Shell()
#include "ShortcutsDialog.hpp"  // ditto -- same singleton shape, same dtor requirement
#include "Log.hpp"
#include "core/Prefs.hpp"

// Shell.cpp -- GLUE. The ctor and the ordered build_ui() pass live here; every
// other method body lives in a category file (see the index in Shell.hpp).

namespace noodle {

Shell::Shell()
    : m_logo_button("shell.logo_button"),
      m_undo_button("shell.undo"),
      m_redo_button("shell.redo"),
      m_menu_button("shell.menu_button"),
      m_view_switch("shell.view_switch", Gtk::Orientation::HORIZONTAL, 0),
      m_view_canvas("shell.view_canvas"),
      m_view_space("shell.view_space"),
      m_view_outline("shell.view_outline"),
      m_view_board("shell.view_board"),
      m_views("shell.views"),
      m_overlay("shell.drawers.overlay"),
      m_welcome("shell.welcome"),
      m_scrim("shell.drawers.scrim", Gtk::Orientation::VERTICAL),
      m_left_tab("shell.drawers.left_tab"),
      m_right_tab("shell.drawers.right_tab"),
      m_left_drawer("shell.drawers.left"),
      m_right_drawer("shell.drawers.right"),
      m_left_panel("shell.drawers.left_panel", Gtk::Orientation::VERTICAL, 8),
      m_right_panel("shell.drawers.right_panel", Gtk::Orientation::VERTICAL, 8),
      m_right_report("shell.drawers.right_report") {
    set_name("shell.window");
}

Shell::~Shell() {
    // s014: an unsaved map's pictures go with it (Save would have copied them).
    if (!m_unsaved.empty()) {
        std::error_code ec;
        std::filesystem::remove_all(m_unsaved, ec);
    }
    // s010: a glow change still waiting for its write goes out now.
    if (m_prefs_save.connected()) {
        m_prefs_save.disconnect();
        core::Prefs p;
        p.glow = m_space.glow();
        core::save_prefs(m_prefs_file, p);
    }
}

// The ordered pass Scott's Controller/MainWindow shape names: construct the
// shell, build the pages, bind actions + accelerators, load persisted state,
// paint. Each step is one call into a category file.
void Shell::build_ui() {
    // The recents path first: bind_actions loads the list from it.
    m_recents_file = recents_file();
    load_look_prefs(); // s010: the glow strength, before the space toolbar reads it
    build_shell();     // zone
    bind_actions();    // bindings
    rebuild_recents_menu();
    update_title();
    view_focus();

    if (auto lg = log::get(log::Area::Shell))
        lg->info("ready -- {} widget(s) registered", 0);  // dump-registry shows the real count
}

}  // namespace noodle
