#pragma once
// SpaceToolbar -- the Space view's tool strip (s006), the canvas toolbar's
// sibling: the same OSD card on the left edge, the same look.
//
//   layout  Sphere (S) . Rings (R)                     -- one radio group
//   view    Bring to centre (Enter) . Zoom in (+) . Zoom out (-) . Fit (Home)
//   scope   Up a level (Backspace) -- M5, only while inside a container
//   edit    New idea (Tab) . Edit (F2) . Tidy (settle into orbit) -- M6
//   nav     Anchor on the selection (A) . Fly (F, a toggle) . Jump (Ctrl+F) -- s009
//
// No tools: in M4 the left button always orbits (the canvas's Pan tool, in
// 3D) and a click always selects -- there is nothing to move or draw yet.
// The view owns the mode; this strip mirrors it (signal_mode_changed).
#include "widgets/Widgets.hpp"
#include "SpaceView.hpp"

#include <functional>
#include <memory>
#include <vector>

namespace noodle {

class SpaceToolbar : public widgets::Box {
public:
    explicit SpaceToolbar(SpaceView& space);

private:
    widgets::Button* add_button(const char* name, const char* icon, const char* tip, std::function<void()> on_click);
    void sync();

    SpaceView&                                    m_space;
    widgets::ToggleButton                         m_sphere, m_rings;
    widgets::ToggleButton                         m_fly;    // s009: mirrors SpaceView::flying()
    std::vector<std::unique_ptr<widgets::Button>> m_buttons;
    bool                                          m_syncing = false;
    widgets::Button*                              m_up = nullptr;   // M5
    // s010: the glow strength -- a button whose popover holds a slider.
    widgets::MenuButton                           m_glow_button;
    widgets::Scale                                m_glow_scale;
};

}  // namespace noodle
