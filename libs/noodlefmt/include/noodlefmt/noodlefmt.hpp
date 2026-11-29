#pragma once
// noodlefmt -- Noodle's map format, as a small library other programs link
// (M9, s013). Folio reads a .noodle with it (R8.1); Noodle itself reads and
// writes map.json through it (model/io/Json.cpp is a thin call into this), so
// there is ONE implementation of the schema (CANON: a pump must be the only
// path).
//
// Standalone: C++20, the standard library and nlohmann/json (header-only, kept
// private to the .cpp). No GTK, no Noodle model. Build it on its own with
//   cmake -S libs/noodlefmt -B build-fmt && cmake --build build-fmt && ./build-fmt/noodlefmt_test
//
// The bundle (a folder):
//   MyMap.noodle/
//     map.json    the map -- this schema
//     images/     the ideas' pictures, named <idea id>.<ext>
//     thumbs/     a cache; ignore it
//
// map.json, version 1 (README.md in this folder has an annotated example):
//   { "format": "noodle", "version": 1,
//     "meta":    { "title", "created", "modified" },
//     "focus":   "<uuid>" | "",
//     "ideas":   [ { "id", "kind", "kind_auto", "shape", "title", "notes",
//                    "colour"?: "#rrggbbaa", "image"?: "images/..",
//                    "container"?: "<uuid>" } ... ]        creation order
//     "threads": [ { "id", "a", "b", "weight" } ... ]       creation order
//     "views":   { "<view>": { "pins"?: { "<uuid>": [x,y,z] },
//                              "camera"?: { "target":[x,y,z], "yaw", "pitch", "distance" },
//                              "hidden"?: [ "<kind>" ... ] } } }
//
// What a reader needs to know about the map itself:
//   * Threads are UNDIRECTED. There is no stored tree: an outline is a reading
//     of the threads from a focus (outline() below is Noodle's own reading).
//   * An idea is in at most one container (`container`, "" = top level); a
//     container is an idea with kind "container" and may have threads too.
//   * Kinds: core, part, embellishment, container. Shapes: rect, rounded,
//     cloud, globe for ideas; box, cloud, sphere for containers.
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace noodlefmt {

inline constexpr int kVersion = 1;                 // the newest map.json this reads and writes
inline constexpr const char* kFormat    = "noodle";
inline constexpr const char* kBundleExt = ".noodle";
inline constexpr const char* kMapFile   = "map.json";
inline constexpr const char* kImagesDir = "images";

// ── values ──────────────────────────────────────────────────────────────────
enum class Kind  { Core, Part, Embellishment, Container };
enum class Shape { Rect, Rounded, Cloud, Globe, Box, Sphere };

std::string_view name(Kind k);                     // "core" ...
std::string_view name(Shape s);                    // "rect" ...
std::optional<Kind>  kind_from(std::string_view s);
std::optional<Shape> shape_from(std::string_view s);
Shape default_shape(Kind k);                       // core globe, part rounded, embellishment rect, container sphere
bool  shape_fits(Kind k, Shape s);                 // containers: box | cloud | sphere; ideas: rect | rounded | cloud | globe

struct Colour {
    std::uint8_t r = 0, g = 0, b = 0, a = 255;
    bool operator==(const Colour&) const = default;
};
std::string           to_hex(const Colour& c);     // "#rrggbbaa", lower case
std::optional<Colour> colour_from(std::string_view s);   // "#rrggbb" or "#rrggbbaa"

struct Vec3 {
    double x = 0, y = 0, z = 0;
    bool operator==(const Vec3&) const = default;
};

// Ids are lower-case RFC 4122 version 4 uuids.
bool valid_id(std::string_view s);

inline constexpr double kMinWeight = 0.05;         // a thread's weight is in [kMinWeight, kMaxWeight]
inline constexpr double kMaxWeight = 100.0;

struct Idea {
    std::string           id;
    Kind                  kind = Kind::Part;
    bool                  kind_auto = true;        // true = Noodle guessed the kind; false = the user chose it
    Shape                 shape = Shape::Rounded;
    std::string           title;
    std::string           notes;
    std::optional<Colour> colour;                  // none = the kind's colour
    std::string           image;                   // bundle-relative ("images/<id>.png"), "" = none
    std::string           container;               // "" = the top level
    bool operator==(const Idea&) const = default;
};

struct Thread {
    std::string id, a, b;                          // a and b: the two ends, either way round
    double      weight = 1.0;
    bool operator==(const Thread&) const = default;
};

// Per-view state Noodle keeps (view names: canvas, sphere, rings, outline,
// board). A reader can ignore all of it.
struct Camera {
    Vec3   target;
    double yaw = 0, pitch = 0, distance = 10;
    bool operator==(const Camera&) const = default;
};
struct View {
    std::map<std::string, Vec3>       pins;        // idea id -> where the hand put it
    std::optional<Camera>             camera;
    std::optional<std::vector<Kind>>  hidden;      // the kinds the view's filter hides
    bool operator==(const View&) const = default;
};

struct Meta {
    std::string title, created, modified;          // created / modified: ISO 8601 UTC
    bool operator==(const Meta&) const = default;
};

struct Map {
    int                          version = kVersion;
    Meta                         meta;
    std::string                  focus;            // "" = none (the first core leads)
    std::vector<Idea>            ideas;            // creation order
    std::vector<Thread>          threads;          // creation order
    std::map<std::string, View>  views;
    bool operator==(const Map&) const = default;

    const Idea* idea(std::string_view id) const;   // nullptr if there is none
};

// ── reading and writing ─────────────────────────────────────────────────────
struct Result {
    bool        ok = false;
    std::string error;                             // why not ("" when ok)
    explicit operator bool() const { return ok; }
};

// map.json text -> a Map. Refuses: not JSON, format != "noodle", a version
// newer than kVersion, bad or duplicate ids, unknown kinds / shapes, values of
// the wrong type. It does NOT check that references resolve: check() does.
// On failure `out` is left empty.
Result parse(std::string_view text, Map& out);

// The map's own rules: every container / thread end / pin / the focus names
// an idea that is there, a container is a container and holds no loop, shapes
// fit kinds, weights in range, one thread per pair, no thread to itself.
Result check(const Map& m);

// A Map -> map.json text: pretty-printed (2 spaces, a trailing newline), user
// text as UTF-8, keys sorted. Noodle writes exactly this.
std::string write(const Map& m);

// A .noodle folder, or a map.json path: read it, parse() it, check() it.
bool   is_bundle(const std::filesystem::path& dir);       // a folder with a map.json
Result read_bundle(const std::filesystem::path& path, Map& out);
// map.json written beside a .tmp and renamed over (never half-written); the
// folder is made if need be. Images are the writer's business.
Result write_bundle(const std::filesystem::path& dir, const Map& m);
// Where an idea's picture is on disk ("" if it has none).
std::filesystem::path image_path(const std::filesystem::path& bundle, const Idea& i);

// ── the outline: Noodle's reading of the map from a focus ──────────────────
// The same rules as Noodle's Outline view (held equal to it by Noodle's
// selftest):
//   * Levels: the top level and each container's members are read
//     separately; a thread between ideas in different containers counts
//     between the two ideas' ancestors that share a level (weights summed); a
//     thread from a container to its own member does not count.
//   * A level's focus: the requested focus (or the map's), or the member of
//     the level that holds it; else its first core; else its most-threaded
//     idea (summed weight); else its first idea.
//   * In a level, an idea hangs under its neighbour one hop nearer the focus
//     (heaviest thread, then creation order). Siblings in creation order.
//   * Clusters the focus cannot reach follow, each from its own root (picked
//     by the same rule), marked reached = false.
//   * A container's rows are its members first, then the ideas hung under it
//     by threads.
//   * `hidden` kinds are left out with their threads; a hidden container's
//     members are read one level up, as if it were not there.
struct Row {
    const Idea* idea = nullptr;
    int         depth = 0;          // 0 = a root
    std::string parent;             // the row above it in the tree ("" = a root)
    bool        reached = true;     // in its level's focus's cluster
    bool        member = false;     // a child because it is INSIDE its parent (else by a thread)
};
std::vector<Row> outline(const Map& m, std::string_view focus = {}, const std::set<Kind>& hidden = {});

}  // namespace noodlefmt
