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
//
// M5 (s007) -- containers in space:
//   * A SCOPE is the container you are inside ("" = the whole map). It is
//     navigation, like the camera: not saved, not a step. The scene stays the
//     one arrangement; going in is the camera flying to the container's frame,
//     its members full strength, everything outside it faint (R3.5).
//   * path() is the breadcrumb: the containers from the top down to a scope.
//   * LOD (R3.6) by size on screen: a block far away is a dot of its kind's
//     colour, nearer its face (the title), close its face and its notes; a
//     container far away is its banner only, its members fade in as it nears.
//     Every level is a ramp, not a switch, so nothing pops.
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

// After a refocus (M5, space.md #7): the yaw that puts the eye on the far
// side of the new centre from `away` (the old focus's new place), so the old
// core sits behind the new one instead of in front of it. Sphere only.
double yaw_away(const Vec3& away);
// What the view uses: keep `current` if `away` is already behind the centre;
// else the far side, turned kSwingAside to whichever side is nearer, so the
// old core peeks out beside the new focus instead of hiding right behind it.
inline constexpr double kSwingAside = 0.6;
double swing_yaw(const Vec3& away, double current);

// ── picking ─────────────────────────────────────────────────────────────────
// The idea the ray (origin, unit dir) hits: blocks as quads facing the camera
// (b.right / b.up), containers as spheres. "" = nothing. `can` (optional)
// says which ideas may be hit: M5 skips what is outside the scope, the scope
// itself, and members too small on screen to be shown.
using PickableFn = std::function<bool(const Uuid&)>;
Uuid pick(const Scene& s, const Vec3& origin, const Vec3& dir, const Basis& b, const PickableFn& can = {});

// ── scopes (M5) ─────────────────────────────────────────────────────────────
// The breadcrumb: containers from the top level down to `scope`, outermost
// first, `scope` last. "" or not a container -> empty.
std::vector<Uuid> path(const Map& m, const Uuid& scope);
// Inside `scope` (any depth)? Everything is inside "".
bool inside(const Map& m, const Uuid& id, const Uuid& scope);
// The sphere that holds a scope: the container's centre, and a radius that
// takes in its frame and every member's block (Rings can reach past the frame).
struct Frame { Vec3 centre; double radius = 0; };
Frame frame(const Map& m, const Scene& s, const Uuid& scope);
// The outer world, seen from inside a scope (R3.5: "faintly visible").
inline constexpr double kOutsideFade = 0.18;
// Scroll out past this many fitted distances inside a scope -> up a level.
inline constexpr double kLeaveFactor = 2.2;
bool leaves(double distance, double fitted);

// ── level of detail (R3.6) ──────────────────────────────────────────────────
// Height on screen, px, of `world` units at `depth` along the view, for a
// vertical field of view `fov_y` (radians) over `viewport_h` px.
double screen_px(double world, double depth, double fov_y, double viewport_h);
double ramp(double lo, double hi, double x);   // smoothstep: 0 below lo, 1 above hi
struct Lod {
    double dot = 0;      // a coloured dot (far)
    double face = 1;     // the block's face: shape, colour, title
    double notes = 0;    // its notes card underneath (close)
};
inline constexpr double kDotPx[2]     = {4, 9};      // dot -> face, block height in px
inline constexpr double kNotesPx[2]   = {58, 80};    // face -> face + notes
inline constexpr double kMembersPx[2] = {30, 60};    // container radius px: banner only -> members
Lod block_lod(double px);
double members_shown(double container_radius_px);

// ── look ────────────────────────────────────────────────────────────────────
// Opacity by hop (R4.1 off-focus dims, R4.6 unreached faint).
double fade(int hop);
// Ease-out cubic, t clamped to [0, 1] (the settle and the wormhole).
double ease(double t);
Vec3 lerp(const Vec3& a, const Vec3& b, double t);

}  // namespace noodle::model::space
