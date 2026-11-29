#pragma once
// SpaceNav -- where you are in Space (s009): an OSD card in the view's
// bottom-right corner.
//
//   Orbiting  Red                          <- the readout: what the camera
//   4.2 away   x +1.0  y +0.6  z +4.0         orbits, how far, on which side
//   Inside  Hue wheel                         (world axes), the innermost
//                                             container your eye is in
//   ( gizmo )    [ ^ ]                     <- the axis triad on its sphere:
//             [<] [jump] [>]                  X red, Y green, Z blue,
//                [ v ]                        right-handed, turning with the
//                                             camera; click an end to look
//                                             along that axis (again: turn
//                                             round). The pad hops to the
//                                             nearest idea that way (the
//                                             arrow keys); the middle jumps.
//
// Shown only in Space. The view owns everything; this mirrors it each frame
// (SpaceView::signal_camera_moved) and forwards clicks.
#include "widgets/Widgets.hpp"
#include "SpaceView.hpp"

#include <gtkmm/drawingarea.h>
#include <gtkmm/grid.h>

#include <memory>
#include <string>
#include <vector>

namespace noodle {

class SpaceNav : public widgets::Box {
public:
    SpaceNav(SpaceView& space, const model::Map& map);
    ~SpaceNav() override { if (m_tick) remove_tick_callback(m_tick); }

private:
    void draw_gizmo(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h);   // category: draw
    int  end_at(double x, double y) const;               // category: input: the gizmo end under (x, y) px, -1 none
    void refresh();                                      // category: sync: the readout, the gizmo

    SpaceView&                                    m_space;
    const model::Map&                             m_map;
    widgets::Label                                m_readout;
    Gtk::DrawingArea                              m_gizmo;
    Gtk::Grid                                     m_pad;
    std::vector<std::unique_ptr<widgets::Button>> m_buttons;
    std::string                                   m_last;      // the readout's markup, to skip no-op updates
    int                                           m_hover = -1;   // gizmo end under the pointer (index into ends())
    guint                                         m_tick = 0;     // refresh at the next frame's start, never inside a paint
};

}  // namespace noodle
