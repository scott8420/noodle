#pragma once
// model::canvas -- the Canvas's plane geometry (M2 s003, layout M3 s004).
// GTK-free, selftested.
//
// CanvasView draws and hit-tests what arrange() returns; nothing here knows
// about Cairo or Pango. Text size is the one thing only the view can measure,
// so it comes in as a SizeFn.
//
//   * Where an idea is: its pin in the view if it has one; else where
//     model::Layout (Plane mode) puts it -- drawn, never written. The layout
//     aims unpinned ideas by structure (hops, threads, weights) and relaxes
//     them around the pins, so a pin can push a neighbour it lands on but
//     never re-aims anything. A drag pins.
//   * `frozen` (a drag in flight): every idea not pinned stays where it was
//     at the press -- no layout runs while the pointer moves, so nothing
//     shuffles under the drag. The layout runs again when it ends.
//   * A container's frame is the union of its members (ideas and inner
//     frames) plus padding and a banner strip on top; an empty container is a
//     fixed-size frame at its own spot. Deepest frames are computed first.
//     The layout sizes a container's block the same way, so the two agree.
//   * `held` ideas (the ones being dragged, with where they were at the
//     press) count toward the frames of the containers they are leaving AT
//     THAT OLD SPOT -- the frames hold still under the drag, so you can pull
//     an idea OUT of a box and drop it somewhere else.
#include "model/Layout.hpp"
#include "model/Map.hpp"

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace noodle::model::canvas {

struct Rect {
    double x = 0, y = 0, w = 0, h = 0;
    bool contains(double px, double py) const { return px >= x && px <= x + w && py >= y && py <= y + h; }
    double cx() const { return x + w / 2; }
    double cy() const { return y + h / 2; }
    bool overlaps(const Rect& o, double gap = 0) const {
        return x - gap < o.x + o.w && o.x - gap < x + w && y - gap < o.y + o.h && o.y - gap < y + h;
    }
    bool operator==(const Rect&) const = default;
};
struct Size { double w = 0, h = 0; };
using SizeFn = std::function<Size(const Idea&)>;

inline constexpr double kPad    = 22;    // frame padding around members
inline constexpr double kBanner = 30;    // the banner strip inside a frame's top
inline constexpr double kEmptyW = 220;   // an empty container
inline constexpr double kEmptyH = 140;
inline constexpr double kRing   = 170;   // free-spot distance from the anchor

struct Scene {
    std::map<Uuid, Vec3> at;              // every idea's centre (a container: its own spot)
    std::map<Uuid, Rect> box;             // ideas: their shape's box; containers: the frame
    std::vector<Uuid>    frames;          // containers, OUTERMOST first (the draw order)
    std::vector<Uuid>    blocks;          // non-containers, creation order (the draw order)
    std::set<Uuid>       provisional;     // placed by the layout, not pinned
    std::map<Uuid, int>  hop;             // the layout's hops from its island's focus (-1: none)
    int                  depth_of(const Uuid& id, const Map& m) const;
};

// Place everything for view `v`. Ideas a Filter hides are left out (and do not
// count toward frames).
Scene arrange(const Map& m, const ViewId& v, const SizeFn& size, const std::map<Uuid, Vec3>& held = {},
              const std::map<Uuid, Vec3>* frozen = nullptr);

// s012 (M8): the box round everything placed (ideas and frames), grown by
// `pad` on every side -- what a picture export covers. {0,0,0,0} if empty.
Rect extent(const Scene& s, double pad = 0);

// The Layout options the canvas uses (pixels, its frame constants).
Layout::Options layout_options(const ViewId& v, const SizeFn& size);

// What is under (x, y): the topmost block, else the deepest frame; "" = none.
Uuid hit(const Scene& s, const Map& m, double x, double y);

// Where a drop at (x, y) lands: the deepest frame under it that is not one of
// `moving` (or inside one of them). "" = the top level.
Uuid drop_target(const Scene& s, const Map& m, double x, double y, const std::set<Uuid>& moving);

// A free centre for a new block of `sz` near `anchor`: the first of eight
// directions at kRing (then 1.6x, 2.2x) whose box overlaps nothing placed.
Vec3 free_spot(const Scene& s, const Vec3& anchor, Size sz);

// A thread's curve is a quadratic Bezier from a to b through this control
// point: the midpoint bowed sideways by 12% of the length (a gentle arc, so
// two threads that share an end don't lie on top of each other).
inline Vec3 bow(const Vec3& a, const Vec3& b) {
    const double dx = b.x - a.x, dy = b.y - a.y;
    return {(a.x + b.x) / 2 - dy * 0.12, (a.y + b.y) / 2 + dx * 0.12, 0};
}
inline Vec3 on_curve(const Vec3& a, const Vec3& c, const Vec3& b, double t) {
    const double u = 1 - t;
    return {u * u * a.x + 2 * u * t * c.x + t * t * b.x, u * u * a.y + 2 * u * t * c.y + t * t * b.y, 0};
}

// The ideas whose box lies wholly inside `r` (rubber-band selection).
std::vector<Uuid> inside(const Scene& s, const Map& m, const Rect& r);

// s008: where the hint card (R1.5) goes, in screen px, for an idea whose box
// on screen is `block`: to its right, 14 px off, top-aligned; no room on the
// right -> its left; then kept 8 px inside a `vw` x `vh` viewport. Both views
// (Canvas and Space) place their card with this.
Rect card_spot(const Rect& block, double cw, double ch, double vw, double vh);

}  // namespace noodle::model::canvas
