#pragma once
// model::Types -- the value types of a Noodle map. GTK-free, header-only.
//
// Everything here is a plain value with ==, so the undo journal can take a
// picture of it (docs/undo.md: "a step is two pictures, not an inverse").
// The enums carry their own text names: the JSON pump and the UI's kind
// dropdown both read kind_name()/shape_name(), so a name cannot drift between
// the file and the screen.
#include <array>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace noodle::model {

// An idea / thread id: a lowercase RFC 4122 v4 uuid string, "" = nil.
// A string (not 16 bytes) because it is the JSON key, the journal key and the
// image file name, and every one of those wants text. See Ids in Map.hpp.
using Uuid = std::string;

// ── Kind (R1.3) -- stored data, not styling ─────────────────────────────────
enum class Kind { Core, Part, Embellishment, Container };

// ── Shape (R1.2) -- one enum for both families ──────────────────────────────
// Ideas use Rect | Rounded | Cloud | Globe; containers use Box | Cloud | Sphere.
// Cloud is legal for both. shape_fits() is the rule; fit_shape() maps a shape
// across when the kind changes family (Rect/Rounded <-> Box, Globe <-> Sphere).
enum class Shape { Rect, Rounded, Cloud, Globe, Box, Sphere };

inline constexpr std::array<Kind, 4>  kAllKinds  = {Kind::Core, Kind::Part, Kind::Embellishment, Kind::Container};
inline constexpr std::array<Shape, 6> kAllShapes = {Shape::Rect, Shape::Rounded, Shape::Cloud,
                                                    Shape::Globe, Shape::Box, Shape::Sphere};

constexpr std::string_view kind_name(Kind k) {
    switch (k) {
        case Kind::Core:          return "core";
        case Kind::Part:          return "part";
        case Kind::Embellishment: return "embellishment";
        case Kind::Container:     return "container";
    }
    return "part";
}
constexpr std::string_view shape_name(Shape s) {
    switch (s) {
        case Shape::Rect:    return "rect";
        case Shape::Rounded: return "rounded";
        case Shape::Cloud:   return "cloud";
        case Shape::Globe:   return "globe";
        case Shape::Box:     return "box";
        case Shape::Sphere:  return "sphere";
    }
    return "rounded";
}
inline std::optional<Kind> kind_from(std::string_view s) {
    for (Kind k : kAllKinds) if (kind_name(k) == s) return k;
    return std::nullopt;
}
inline std::optional<Shape> shape_from(std::string_view s) {
    for (Shape x : kAllShapes) if (shape_name(x) == s) return x;
    return std::nullopt;
}

constexpr bool shape_fits(Kind k, Shape s) {
    if (k == Kind::Container) return s == Shape::Box || s == Shape::Cloud || s == Shape::Sphere;
    return s == Shape::Rect || s == Shape::Rounded || s == Shape::Cloud || s == Shape::Globe;
}
constexpr Shape fit_shape(Kind k, Shape s) {
    if (shape_fits(k, s)) return s;
    if (k == Kind::Container) return s == Shape::Globe ? Shape::Sphere : Shape::Box;
    return s == Shape::Sphere ? Shape::Globe : Shape::Rounded;
}
constexpr Shape default_shape(Kind k) {
    switch (k) {
        case Kind::Core:          return Shape::Globe;
        case Kind::Part:          return Shape::Rounded;
        case Kind::Embellishment: return Shape::Rect;
        case Kind::Container:     return Shape::Sphere;
    }
    return Shape::Rounded;
}

// ── Colour -- 8-bit RGBA; "#rrggbbaa" in the file ───────────────────────────
struct Colour {
    std::uint8_t r = 0, g = 0, b = 0, a = 255;
    bool operator==(const Colour&) const = default;
};

// ── Vec3 -- a position in a view's space (2D views leave z = 0) ─────────────
// Not glm: model/ stays dependency-free; the GL side converts at the seam.
struct Vec3 {
    double x = 0, y = 0, z = 0;
    bool operator==(const Vec3&) const = default;
};

// ── ImageRef (R1.4) -- a path RELATIVE TO THE BUNDLE, e.g. "images/<id>.png" ─
struct ImageRef {
    std::string path;
    bool operator==(const ImageRef&) const = default;
};

// ── Idea (R1) ───────────────────────────────────────────────────────────────
struct Idea {
    Uuid                    id;
    Kind                    kind = Kind::Part;
    bool                    kind_auto = true;   // R1.6: true = guessed; false = the user chose it (never re-guessed)
    Shape                   shape = Shape::Rounded;
    std::string             title;
    std::string             notes;
    std::optional<Colour>   colour;             // nullopt = from kind + region (the view decides)
    std::optional<ImageRef> image;
    Uuid                    container;          // R3.3: exactly one; "" = the map's top level
    std::int64_t            order = 0;          // creation order: file order + stable outline ties
    bool operator==(const Idea&) const = default;
};

// ── Thread (R2) -- undirected; parentage is computed from hops ──────────────
struct Thread {
    Uuid   id;
    Uuid   a, b;            // the two ends (a != b; one thread per pair)
    double weight = 1.0;    // R2.3: > 0, default 1
    std::int64_t order = 0;
    bool operator==(const Thread&) const = default;
};

inline constexpr double kMinWeight = 0.05;
inline constexpr double kMaxWeight = 100.0;

// ── Per-view state (R5.2) ───────────────────────────────────────────────────
// ViewId is the view's stable text name; the file keys views by it.
using ViewId = std::string;
namespace views {
inline const ViewId kCanvas  = "canvas";
inline const ViewId kOutline = "outline";
inline const ViewId kCluster = "cluster";
inline const ViewId kSphere  = "sphere";
inline const ViewId kRings   = "rings";
inline const ViewId kBoard   = "board";
}  // namespace views

// Orbit camera. NOT undoable (R9.1) -- written outside the journal.
struct Camera {
    Vec3   target;              // what it orbits (the focus, usually)
    double yaw = 0, pitch = 0;  // radians
    double distance = 10;       // from target
    bool operator==(const Camera&) const = default;
};

// R5.1 filters: the kinds a view hides. Navigation-like, NOT undoable.
struct Filter {
    std::set<Kind> hidden;
    bool shows(Kind k) const { return !hidden.contains(k); }
    bool operator==(const Filter&) const = default;
};

// ── Meta ────────────────────────────────────────────────────────────────────
inline constexpr int kFormatVersion = 1;
struct Meta {
    std::string title;
    std::string created;    // ISO 8601 UTC, set when the map is made
    std::string modified;   // ISO 8601 UTC, set on save
    bool operator==(const Meta&) const = default;
};

}  // namespace noodle::model
