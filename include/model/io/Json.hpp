#pragma once
// model::io::Json -- map.json, encode and decode in the same file (CANON: a
// pump is one file, both directions). s013 (M9): the schema itself lives in
// libs/noodlefmt (the reader Folio links); this is the thin seam between it
// and the model's Map, so there is one implementation of the format.
//
// Schema (version 1) -- docs/model.md has the annotated example:
//   { "format": "noodle", "version": 1,
//     "meta":    { "title", "created", "modified" },
//     "focus":   "<uuid>" | "",
//     "ideas":   [ { "id", "kind", "kind_auto", "shape", "title", "notes",
//                    "colour"?: "#rrggbbaa", "image"?: "images/..",
//                    "container"?: "<uuid>" } ... ]        creation order
//     "threads": [ { "id", "a", "b", "weight" } ... ]       creation order
//     "views":   { "<view>": { "pins": { "<uuid>": [x,y,z] },
//                              "camera": { "target":[x,y,z], "yaw", "pitch", "distance" },
//                              "hidden": [ "<kind>" ... ] } } }
// The map title lives in meta.title (it is the undoable "m:title" record).
// `order` is not written: array position IS the order, renumbered 1.. on load.
#include "model/Map.hpp"

#include <string>

namespace noodlefmt { struct Map; }

namespace noodle::model::io {

// Pretty-printed (2-space indent, trailing newline): map.json is meant to be
// readable and diffable.
std::string to_json(const Map& m);
// The map as noodlefmt's plain values (what to_json writes): the selftest
// holds noodlefmt's outline to the model's with it.
noodlefmt::Map to_format(const Map& m);

struct LoadResult {
    bool        ok = false;
    std::string error;     // why not, for the UI ("" when ok)
};
// Replaces `m` wholly (Map::Loading -- not a step; the caller clears its
// journal). On failure `m` is left reset (empty), never half-loaded.
// Refuses: not JSON, format != "noodle", version > kFormatVersion, bad ids,
// unknown kind/shape, and anything Map::validate() rejects.
LoadResult from_json(Map& m, const std::string& text);

}  // namespace noodle::model::io
