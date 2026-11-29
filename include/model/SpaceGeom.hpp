#pragma once
// model::space -- the Space view's geometry (M4, s006). GTK-free, selftested.
//
// SpaceView (Gtk::GLArea) is a thin projection of what this returns (RULES:
// "the GL side stays a thin projection of already-tested positions"). Nothing
// here knows about OpenGL, glm or Pango; the view measures text (a SizeFn in
// world units) and paints.
//
//   * Where an idea is: where model::Layout puts it in Sphere or Rings mode
//     around the map's focus (R4.2 / R4.3). Space has no pins yet -- nothing
//     is dragged in 3D in M4.
//   * Rings recede: the layout stacks ring h at z = +h * dz (toward its
//     "front"); here z is flipped so deeper rings go AWAY from the default
//     camera, a tunnel you look down.
//   * A thread is a quadratic Bezier between its ends through a LIFTED
//     midpoint: pushed outward, away from the focus, so ribbons arc around the
//     core instead of cutting through it (ARCHITECTURE "SpaceView").
//   * The camera orbits a target: yaw about +y, pitch up, distance out. Yaw 0
//     pitch 0 looks down -z from +z (the layout's front faces you).
//   * Picking is CPU-side: a ray against camera-facing quads (blocks) and
//     spheres (containers), nearest wins, a block beats the container it is in.
#include "model/Layout.hpp"
#include "model/Map.hpp"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace noodle::model::space {

enum class Mode { Sphere, Rings };
const ViewId& view_of(Mode m);            // kSphere / kRings: whose camera and filter

struct Size { double w = 1, h = 1; };      // world units
using SizeFn = std::function<Size(const Idea&)>;

struct Block {
    Vec3   at;                   // centre
    double w = 1, h = 1;         // a block: its billboard; a container: its frame (radius = max / 2)
    int    hop = -1;             // from its scope's focus; -1 = unreached (R4.6)
    bool   container = false;
    Uuid   scope{};              // the container it sits in ("" = top level)
    double radius() const { return (w > h ? w : h) / 2; }
};
struct Ribbon {
    Uuid   id, a, b;
    Vec3   pa, pc, pb;           // ends and the lifted control point
    double weight = 1;
};
struct Scene {
    std::map<Uuid, Block> blocks;    // every shown idea
    std::vector<Uuid>     order;     // creation order
    std::vector<Ribbon>   ribbons;   // threads whose ends are both shown (not container <-> its own member)
    Uuid                  focus;     // the top level's focus ("" = empty map)
    double                radius = 0;   // farthest block edge from the origin
};

// The layout's options in world units: dr / gap / pad scaled for billboards.
Layout::Options layout_options(Mode m, const SizeFn& size);
Scene arrange(const Map& m, Mode mode, const SizeFn& size);

// ── curves ──────────────────────────────────────────────────────────────────
Vec3 lift(const Vec3& a, const Vec3& b);                     // the control point
Vec3 on_curve(const Vec3& a, const Vec3& c, const Vec3& b, double t);

// ── camera ──────────────────────────────────────────────────────────────────
struct Basis { Vec3 forward, right, up; };                  // unit; forward = eye -> target
Vec3  eye(const Camera& c);
Basis basis(const Camera& c);
// How far back a camera with vertical field of view `fov_y` (radians) and
// width / height `aspect` must stand to see a sphere of `radius` whole.
double fit_distance(double radius, double fov_y, double aspect);
inline constexpr double kMinDistance = 1.5;
inline constexpr double kMaxDistance = 400;
inline constexpr double kMaxPitch    = 1.45;   // just short of straight up / down

// ── picking ─────────────────────────────────────────────────────────────────
// The idea the ray (origin, unit dir) hits: blocks as quads facing the camera
// (b.right / b.up), containers as spheres. "" = nothing.
Uuid pick(const Scene& s, const Vec3& origin, const Vec3& dir, const Basis& b);

// ── look ────────────────────────────────────────────────────────────────────
// Opacity by hop (R4.1 off-focus dims, R4.6 unreached faint).
double fade(int hop);
// Ease-out cubic, t clamped to [0, 1] (the settle and the wormhole).
double ease(double t);
Vec3 lerp(const Vec3& a, const Vec3& b, double t);

}  // namespace noodle::model::space
