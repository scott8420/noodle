#pragma once
// model::space -- navigation in Space (s009). GTK-free, selftested.
//
// Scott's asks (2026-11-29): an XYZ axis triad that turns with the camera
// (right-hand rule, X red / Y green / Z blue); anchor on any idea and see
// where you are relative to it, in or out; move about inside a region and
// change your point of view; jump to an idea by typing its name; hop to the
// nearest idea up / down / left / right. The numbers for all of it live here;
// SpaceView / SpaceNav (the widget) are thin projections.
//
//   * World axes: X right, Y up, Z toward you at the default view (yaw 0,
//     pitch 0) -- right-handed. The gizmo projects each axis through the
//     camera's basis: screen x = axis . right, y = axis . up, depth = axis .
//     (-forward) (> 0 points at you).
//   * snap(): the camera looks along an axis at its target, from the named
//     side. +Y / -Y stop just short of straight down / up (kMaxPitch).
//   * look(): turn your head -- the eye stays, the target swings round it.
//     fly(): step -- eye and target move together along the camera's own
//     forward / right / up.
//   * hop(): from a point on screen, in a direction, the idea that is most
//     "that way": inside a 65-degree cone, nearest along the way, sideways
//     distance counting double.
//   * find(): the jump list -- title exact, title start, a word start, inside
//     the title, inside the notes; ties in creation order.
//   * where(): what the readout says -- how far the eye is from the anchor,
//     on which side (x / y / z), and the innermost container the eye is
//     inside (a physical in / out, not the breadcrumb's scope).
#include "model/SpaceGeom.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace noodle::model::space {

// ── the axis gizmo ──────────────────────────────────────────────────────────
struct GizmoEnd {
    int    axis = 0;     // 0 X, 1 Y, 2 Z
    int    sign = 1;     // +1 the labelled end, -1 the other
    double x = 0, y = 0; // on screen, unit radius, y UP
    double depth = 0;    // > 0 toward the viewer
};
// The six ends, back to front (draw in this order; hit-test in reverse).
std::vector<GizmoEnd> gizmo(const Basis& b);
// Which end a point (unit radius, y up) lands on, front-most first; -1 none.
int gizmo_hit(const std::vector<GizmoEnd>& ends, double x, double y, double r);
// The camera looking along `axis` at its target from the `sign` side; the
// target and distance are kept. Snapping to where you already are flips you
// to the other side (a second click turns round).
Camera snap(const Camera& c, int axis, int sign);
bool looks_along(const Camera& c, int axis, int sign);

// ── look and fly ────────────────────────────────────────────────────────────
Camera look(const Camera& c, double dyaw, double dpitch);              // eye stays
Camera fly(const Camera& c, double forward, double right, double up);  // both move
// World units per second, scaled to the scene (a small map is not crossed in
// a blink, a big one is not a crawl).
double fly_speed(double scene_radius);

// ── anchor ──────────────────────────────────────────────────────────────────
// How far from an anchor of `radius` the camera should sit, given where it is
// now: keep the distance if it is sensible, else bring it within 3..12 radii.
double anchor_distance(double current, double radius);

// ── hop ─────────────────────────────────────────────────────────────────────
struct OnScreen { Uuid id; double x = 0, y = 0; };   // px, y DOWN
inline constexpr double kHopCone = 65.0;             // degrees either side
// From (x0, y0) toward (dx, dy) (y down: up is dy = -1). `from` is skipped.
// "" = nothing that way.
Uuid hop(const std::vector<OnScreen>& c, double x0, double y0, double dx, double dy, const Uuid& from = {});
// No selection yet: the one nearest the point (the screen's centre).
Uuid nearest(const std::vector<OnScreen>& c, double x0, double y0);

// ── jump ────────────────────────────────────────────────────────────────────
std::vector<Uuid> find(const Map& m, std::string_view query, std::size_t limit = 8);

// ── where you are ───────────────────────────────────────────────────────────
struct Where {
    Vec3   rel;              // eye - anchor point, world axes
    double distance = 0;
    Uuid   inside;           // the innermost container the eye is in ("" = none)
    bool   in_anchor = false;   // the anchor is a container and the eye is in it
};
Where where(const Map& m, const Scene& s, const Vec3& eye, const Vec3& anchor_at, const Uuid& anchor);
// "+3.1" / "-0.4" / "0.0": one decimal, always signed (the readout's x y z).
std::string signed1(double v);

}  // namespace noodle::model::space
