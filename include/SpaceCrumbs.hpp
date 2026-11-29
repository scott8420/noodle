#pragma once
// SpaceCrumbs -- the Space view's breadcrumb (M5, s007; R3.5 "a breadcrumb
// shows and jumps the path"). A small OSD card at the top centre of the view:
//
//   [Map]  ›  [Hue wheel]  ›  Reds
//
// Each level but the last is a flat button that flies back out to it; the
// last is where you are. Shown only in Space and only inside a container --
// at the top level there is no path to show. The view owns the scope; this
// mirrors it (SpaceView::signal_scope_changed).
#include "widgets/Widgets.hpp"
#include "SpaceView.hpp"

namespace noodle {

class SpaceCrumbs : public widgets::Box {
public:
    SpaceCrumbs(SpaceView& space, const model::Map& map);
    void set_active(bool in_space);   // the Shell: Space is showing (or not)

private:
    void rebuild();

    SpaceView&        m_space;
    const model::Map& m_map;
    bool       m_active = false;
};

}  // namespace noodle
