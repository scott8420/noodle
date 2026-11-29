#pragma once
// model::examples -- maps that ship with Noodle (s005). GTK-free, selftested.
//
// The HSV example is BUILT here, in code, with the model's own types, and the
// copy that ships (resources/examples/HSV.noodle/map.json, compiled into the
// binary's gresource) is that build written out by
//     noodle_selftest --write-hsv <dir>/HSV.noodle
// The selftest proves the two have not drifted: it rebuilds the map and
// compares to_json() with the shipped file byte for byte. So the example is
// edited HERE, then regenerated -- never hand-edited as JSON.
//
// It is deterministic on purpose (seeded ids, fixed dates): the same build
// always writes the same bytes, which is what lets the drift check be exact.
#include "model/Map.hpp"

namespace noodle::model::examples {

// HSV -> 8-bit RGB. h in degrees (any value; wrapped to [0, 360)), s and v in
// [0, 1] (clamped). The textbook sextant formula; s = 0 gives a grey of v.
Colour hsv(double h_deg, double s, double v);

// Replace `m` with the HSV colour model example (under Map::Loading: not a
// step -- the caller clears its journal). Focus = the "HSV" core.
void build_hsv(Map& m);

// Where the shipped copy lives inside the app's gresource bundle.
inline constexpr const char* kHsvResource = "/io/github/scott8420/Noodle/examples/HSV.noodle/map.json";

}  // namespace noodle::model::examples
