#pragma once
// model::space -- the wow pass (M6, s008). GTK-free, selftested.
//
// The motion and the look the Space view adds on top of where things are
// (SpaceGeom.hpp). Every number the view animates or blurs by comes from
// here, so the GL side stays a thin projection (RULES):
//
//   * settle()       the ease every glide uses: out fast, a small overshoot,
//                    back to rest -- "Tidy animates as a settling" (R6.2).
//   * orbit_path()   a block travels AROUND the focus, not through it: its
//                    direction turns on a great circle while its distance
//                    from the centre eases -- ideas settle into orbit.
//   * bloom_parent() where a new idea grows from: its nearest neighbour back
//                    toward the focus (R6.2: "new ideas bloom outward from
//                    their parent"); bloom_size() is how big it is meanwhile.
//   * drift()        the gentle idle float (R6.2), a few hundredths of a unit,
//                    each idea on its own phase. Paint only: picking ignores it.
//   * thread_glow()  the four levels of a ribbon: dimmed (something else is
//                    held), idle, hover, select (ARCHITECTURE, R2.5).
//   * pulse()        the select pulse: a bright bead running along a selected
//                    idea's ribbons, away from it.
//   * dof_blur()     depth of field: how soft a billboard is (a texture LOD
//                    bias) by how far it sits from the focused depth (R4.1).
#include "model/Map.hpp"
#include "model/SpaceGeom.hpp"

namespace noodle::model::space {

// ── motion ──────────────────────────────────────────────────────────────────
// 0 at t <= 0, exactly 1 at t >= 1, rises fast, overshoots by at most
// kSettleOvershoot, and comes back. (An ease-out-back with a gentle constant.)
inline constexpr double kSettleOvershoot = 0.05;
double settle(double t);

// From `a` to `b` around `centre`, at progress `t` (already eased; may pass 1
// a little -- the overshoot). The direction from the centre turns on the
// great circle; the distance from the centre is interpolated. Ends exact.
// Next to the centre, or straight through it, it falls back to a straight line.
Vec3 orbit_path(const Vec3& a, const Vec3& b, const Vec3& centre, double t);

// A new idea's parent in the scene: of its neighbours that are shown, the one
// nearest the focus (lowest hop, unreached last), heaviest thread on a tie;
// none -> its container if shown; else "" (it grows from the centre).
Uuid bloom_parent(const Map& m, const Scene& s, const Uuid& id);
// How big a blooming idea is drawn, 0 -> 1 over the glide (t raw, not eased):
// it opens out with the settle, never below 0.
double bloom_size(double t);

// The idle float of one idea at `seconds`: a small Lissajous offset, phase and
// rate from the id, never longer than `amplitude`.
inline constexpr double kDriftAmplitude = 0.05;   // world units (a block is ~1.2 wide)
Vec3 drift(const Uuid& id, double seconds, double amplitude = kDriftAmplitude);

// ── threads ─────────────────────────────────────────────────────────────────
enum class Glow { Dimmed, Idle, Hover, Select };
struct GlowLook {
    double alpha;    // the ribbon's opacity (times its hop fade)
    double width;    // times the weight width
    double halo;     // how much of it goes into the bloom layer
};
GlowLook thread_glow(Glow g);

// The select pulse at `s` along a ribbon (0 = the selected end, 1 = the far
// end) at `seconds`: a bead of width kPulseWidth that runs out along the
// ribbon once every kPulsePeriod seconds. 0..1.
inline constexpr double kPulsePeriod = 1.6;
inline constexpr double kPulseWidth  = 0.09;
double pulse(double s, double seconds);

// ── depth of field ──────────────────────────────────────────────────────────
// How soft something at `depth` (along the view) is when the camera focuses at
// `focus_depth` (the orbit distance): 0 (sharp) within kDofBand of it, then
// ramping to kDofMax mip levels a whole focus depth away. In front of the
// focus softens a little faster than behind it, as a lens does.
inline constexpr double kDofBand = 0.18;   // fraction of focus_depth kept sharp
inline constexpr double kDofMax  = 2.4;    // texture LOD bias at most
double dof_blur(double depth, double focus_depth);

}  // namespace noodle::model::space
