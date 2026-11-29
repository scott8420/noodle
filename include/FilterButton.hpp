#pragma once
// FilterButton -- the header's filter (M7, s011; R5.1 "filters (e.g. cores
// only, hide embellishments) over any view"). A funnel MenuButton whose
// popover edits the SHOWN view's model::Filter: a switch per kind (with how
// many there are) and three presets -- Everything, Cores only, No
// embellishments.
//
//   * Each view keeps its own filter (ViewState, R5.2's "each keeps its own"):
//     the Shell tells this button which view is showing (set_view).
//   * A filter is navigation-like: not a step, never in Ctrl+Z (model.md);
//     saved with the map like the camera.
//   * While the shown view hides anything the button is highlighted and its
//     tooltip says what is hidden.
#include "widgets/Widgets.hpp"
#include "model/Map.hpp"

#include <gtkmm/checkbutton.h>
#include <gtkmm/popover.h>
#include <sigc++/signal.h>

#include <array>
#include <string>

namespace noodle {

class FilterButton : public widgets::MenuButton {
public:
    explicit FilterButton(model::Map& map);
    void set_view(const model::ViewId& v, const std::string& label);   // the shown view, "Canvas" etc.
    void sync();                                                       // checks + highlight from the map
    sigc::signal<void()>& signal_changed() { return m_changed; }        // a filter changed: views re-read

private:
    void set_filter(const model::Filter& f);

    model::Map&        m_map;
    model::ViewId      m_view;
    std::string        m_label;
    Gtk::Popover       m_pop;
    widgets::Label     m_heading;
    std::array<Gtk::CheckButton, 4> m_checks;
    bool               m_syncing = false;
    sigc::signal<void()> m_changed;
};

}  // namespace noodle
