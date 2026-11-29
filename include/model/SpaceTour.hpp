#pragma once
// model::space::tour -- the fly-through's camera path (M9, s013). GTK-free,
// selftested; the Space view samples it frame by frame and pipes the frames
// to ffmpeg (core/Recorder). RULES: the GL side stays a thin projection --
// every place the camera goes in the video is decided here.
//
// The path, from the view as you left it framed (the overview):
//   1. a beat on the overview (kTourIntro);
//   2. the stops: the focus, then the ideas nearest it in the outline's order
//      (hop 1, then hop 2 ...), skipping embellishments and ideas the focus
//      can't reach, at most max_stops. For each: a glide there (kTourMove,
//      pulling back a little mid-way so the move reads as a hop, not a
//      zoom), then a hold (kTourHold) that turns slowly round it. A stop is
//      seen from outside the map -- the eye beyond it, away from the centre --
//      so the focus sits behind what you are looking at;
//   3. back out to the overview (kTourReturn) and half a turn round the whole
//      map (kTourOrbit), easing in and out.
// A map with nothing to visit (empty, or one idea) gets the overview and one
// full slow turn.
//
// Every leg starts where the last one ended (no jumps); pitch stays inside
// kMaxPitch; the same map and overview give the same path.
#include "model/Map.hpp"
#include "model/SpaceGeom.hpp"

#include <vector>

namespace noodle::model::space {

inline constexpr double kTourIntro  = 1.2;   // seconds on the overview first
inline constexpr double kTourMove   = 1.9;   // stop to stop
inline constexpr double kTourHold   = 1.7;   // at a stop, turning slowly
inline constexpr double kTourSpin   = 0.35;  // radians turned during a hold
inline constexpr double kTourLift   = 0.45;  // mid-move pull back (times the distance)
inline constexpr double kTourReturn = 2.4;   // the last stop back to the overview
inline constexpr double kTourOrbit  = 5.0;   // the closing half turn
inline constexpr double kTourAlone  = 10.0;  // nothing to visit: one full turn
inline constexpr int    kTourStops  = 7;     // the focus + six
inline constexpr int    kTourFps    = 30;

struct TourOptions {
    int    max_stops = kTourStops;
    double fov_y  = 0.785398;   // the view's vertical field of view (radians)
    double aspect = 16.0 / 9;   // the video's width / height
};

struct Leg {
    enum class Kind { Hold, Move, Orbit };
    Kind   kind = Kind::Hold;
    double start = 0, seconds = 0;
    Camera from, to;            // Hold: to = from turned by kTourSpin; Orbit: to.yaw = from.yaw + the turn
};

struct Tour {
    std::vector<Leg>  legs;
    std::vector<Uuid> stops;    // in visiting order, the focus first
    double            seconds = 0;
    Camera at(double t) const;  // t clamped to [0, seconds]
    int frames(int fps = kTourFps) const;   // ceil(seconds * fps), at least 1
};

// Where to stand to look at `b` from outside the map: target its centre, the
// eye beyond it from `centre` (fallback: the direction of `from`'s eye), far
// enough to see it and a little round it.
Camera stop_camera(const Block& b, const Vec3& centre, const Camera& from, const TourOptions& o);

// The stops for `scene` (see above): ids in visiting order.
std::vector<Uuid> tour_stops(const Map& m, const Scene& s, Mode mode, int max_stops);

Tour tour(const Map& m, const Scene& s, Mode mode, const Camera& overview, const TourOptions& o = {});

// The ease each move uses: 0 -> 1, flat at both ends (smootherstep). (SpaceGeom's ease() is the glides' ease-out.)
double smooth(double t);

}  // namespace noodle::model::space
