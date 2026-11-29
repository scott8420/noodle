#pragma once
// CanvasToolbar -- the vertical tool strip floating on the canvas's left edge
// (s005). GNOME shape: a rounded OSD card of flat icon buttons, symbolic
// icons, a tooltip with each button's key, groups split by separators.
//
//   tools   Select (V) . Band select (B) . Pan (H) . Thread (T)
//   shapes  Core (1) . Part (2) . Embellishment (3) . Cloud (4) . Container (5)
//   view    Zoom in (+) . Zoom out (-) . Fit map (Home) . Tidy canvas
//
// The tools and shapes are ONE radio group: exactly one is down, and a shape
// is a tool (Place with that stamp). The canvas owns the state; this strip
// only mirrors it (signal_tool_changed), so a key and a click can't disagree.
// The view buttons call the canvas: zoom about the centre, fit, tidy.
#include "widgets/Widgets.hpp"
#include "CanvasView.hpp"

#include <gtkmm/togglebutton.h>

#include <functional>
#include <memory>
#include <vector>

namespace noodle {

class CanvasToolbar : public widgets::Box {
public:
    explicit CanvasToolbar(CanvasView& canvas);

private:
    struct Item {
        CanvasView::Tool  tool;
        CanvasView::Stamp stamp;
        std::unique_ptr<widgets::ToggleButton> button;
    };
    void add_tool(const char* name, const char* icon, const char* tip,
                  CanvasView::Tool tool, CanvasView::Stamp stamp = {});
    void add_button(const char* name, const char* icon, const char* tip, std::function<void()> on_click);
    void add_separator();
    void sync();                            // the canvas's tool -> which button is down

    CanvasView&        m_canvas;
    std::vector<Item>  m_items;
    std::vector<std::unique_ptr<widgets::Button>> m_buttons;
    bool               m_syncing = false;
};

}  // namespace noodle
