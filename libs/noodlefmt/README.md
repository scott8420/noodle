# noodlefmt

Noodle's map format as a small C++20 library: read and write a `.noodle`
bundle, check it, and read it as an outline. Folio links it to open Noodle
maps; Noodle reads and writes its own `map.json` through it, so there is one
implementation of the format.

Needs only the standard library and [nlohmann/json](https://github.com/nlohmann/json)
(header-only, used privately). No GTK, nothing else from Noodle.

## Build

```bash
cmake -S libs/noodlefmt -B build-fmt
cmake --build build-fmt
./build-fmt/noodlefmt_test
```

From another project: copy this folder (or add it as a subdirectory) and

```cmake
add_subdirectory(noodlefmt)            # set NOODLEFMT_JSON_DIR if json.hpp is elsewhere
target_link_libraries(folio PRIVATE noodlefmt)
```

`NOODLEFMT_JSON_DIR` is the folder holding `json.hpp`. Left empty, it looks in
`noodlefmt/third_party/`, then Noodle's `../../third_party/`, then for a system
`<nlohmann/json.hpp>` (Fedora: `json-devel`).

## Use

```cpp
#include <noodlefmt/noodlefmt.hpp>

noodlefmt::Map map;
if (auto r = noodlefmt::read_bundle("Novel.noodle", map); !r) {
    std::cerr << "can't open: " << r.error << "\n";
    return;
}
std::cout << map.meta.title << "\n";
for (const auto& row : noodlefmt::outline(map)) {
    std::cout << std::string(row.depth * 2, ' ') << row.idea->title;
    if (!row.idea->notes.empty()) std::cout << " -- " << row.idea->notes;
    std::cout << "\n";
}
```

## The bundle

```
Novel.noodle/
  map.json    the map (below)
  images/     ideas' pictures, named <idea id>.<ext>   (image_path() finds one)
  thumbs/     a cache: ignore it
```

## map.json (version 1)

```json
{
  "format": "noodle",
  "version": 1,
  "meta":  { "title": "Novel", "created": "2026-11-29T01:15:29Z", "modified": "2026-11-29T02:00:00Z" },
  "focus": "2c1d52f9-1a76-4cfa-8f1e-0d6f6c0b7a11",
  "ideas": [
    { "id": "2c1d52f9-1a76-4cfa-8f1e-0d6f6c0b7a11", "kind": "core", "kind_auto": false,
      "shape": "globe", "title": "Novel", "notes": "The book." },
    { "id": "8b0e...", "kind": "container", "kind_auto": false, "shape": "sphere",
      "title": "Cast", "notes": "" },
    { "id": "51aa...", "kind": "part", "kind_auto": true, "shape": "rounded",
      "title": "Ada", "notes": "", "colour": "#e0a040ff", "container": "8b0e..." }
  ],
  "threads": [
    { "id": "c3f0...", "a": "2c1d...", "b": "51aa...", "weight": 1.0 }
  ],
  "views": { "sphere": { "camera": { "target": [0, 0, 0], "yaw": 0.4, "pitch": 0.2, "distance": 12 },
                         "hidden": [] } }
}
```

- **Ideas** are in creation order. `kind` is core, part, embellishment or
  container; `kind_auto` says Noodle guessed it (false: the user chose it).
  `shape` is rect, rounded, cloud or globe for ideas; box, cloud or sphere for
  containers. `colour` (`#rrggbbaa`), `image` (a path inside the bundle) and
  `container` (the id of the container it is in) are left out when unset.
- **Threads are undirected**: `a` and `b` are just the two ends. One thread per
  pair, never to itself, weight in [0.05, 100]. There is no stored tree.
- **The outline is a reading**, not stored: `outline()` hangs each idea under
  its neighbour one hop nearer the focus (heaviest thread, then creation
  order), reads each container's members as their own level, and puts the
  clusters the focus can't reach last (`reached = false`). It is exactly what
  Noodle's Outline view shows; Noodle's selftest holds the two equal.
- **views** is Noodle's per-view state (pins, camera, the kinds a filter
  hides). A reader can ignore it.
- `parse()` refuses a newer `version` rather than misreading it.

MIT, like Noodle.
