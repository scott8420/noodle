#pragma once
// model::Layout -- the layout engine (M3, s004). GTK-free, selftested.
//
// Turns the graph (ideas + weighted threads) and a focus into a position per
// idea. ARCHITECTURE "Layout" is the plan; docs/layout.md is what was built
// and every call made on the way.
//
// Split class (RULES placement table); this header is the index.
//   Layout.cpp             -- run(): the entry; scopes (one per container
//                             level), lifted threads, hops, focus choice;
//                             the top-down pass that places members and
//                             lets pins win
//   Layout_shells.cpp      -- directions and mixes: shell 1 spread evenly
//                             (circle / Fibonacci sphere), deeper ideas at
//                             the weighted mix of their parents, siblings
//                             fanned, radii that fit; components (Plane)
//   Layout_tidy.cpp        -- relax(): overlap removal that keeps rough
//                             positions; pinned items never move
//   Layout_containers.cpp  -- recursion: deepest container first, its
//                             content's size becomes its block's size; the
//                             frame <-> members offset
//
// The rules it keeps:
//   * Deterministic. No randomness, iteration in creation order: the same
//     map always lays out the same way (the selftest pins positions).
//   * Pure. It reads the Map and writes nothing; positions are never stored
//     (a pin is the hand's, Tidy forgets pins).
//   * Pins win. A pinned idea (in Options::view) keeps its hand position;
//     the others relax around it.
//   * Structure, not pins, decides where unpinned ideas aim: their targets
//     come from hops and threads only, so moving one idea by hand never
//     re-aims another -- it can only push a neighbour it now overlaps.
#include "model/Map.hpp"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace noodle::model {

class Layout {
public:
    // Plane  -- the Canvas / Cluster: the shell layout flattened to 2D, each
    //           connected cluster on its own, clusters packed in rows.
    // Sphere -- R4.2/R4.3: shells around the focus in 3D, hop = radius.
    // Rings  -- the same directions flattened to a circle, z = hop (R4.3).
    enum class Mode { Plane, Sphere, Rings };

    struct Extent {
        double w = 1, h = 1;   // full width / height in layout units
        bool operator==(const Extent&) const = default;
    };
    using ExtentFn = std::function<Extent(const Idea&)>;

    struct Options {
        Mode     mode = Mode::Sphere;
        ViewId   view;                  // whose pins win and whose filter hides ("" = neither)
        ExtentFn extent;                // a block's size; null = 1 x 1 (containers: from content)
        double   dr = 3.0;              // least spacing between shells
        double   dz = 2.5;              // Rings: depth per hop
        double   gap = 0.4;             // least clearance between blocks
        double   pad = 0.6;             // container: clearance around its content
        double   banner = 0;            // container: extra strip on top (Plane: the banner)
        Extent   empty{3, 2};           // an empty container
        int      iterations = 120;      // relax budget per scope
        Uuid     focus;                 // "" = the map's focus (else the default rule)
        std::map<Uuid, Vec3> held;      // treated as pinned here (a drag in flight)
    };
    // The Canvas's numbers (pixels): CanvasGeom passes its own frame constants.
    static Options plane(const ViewId& v, ExtentFn extent, double pad, double banner, Extent empty);

    struct Placed {
        Vec3   at;            // centre (a container: its frame's centre)
        Extent size;          // the block (a container: its frame)
        int    hop = -1;      // hops from its scope's focus; -1 = unreached (R4.6: far back, faint)
        bool   pinned = false;
        Uuid   scope;         // the container it was laid out in ("" = top level)
    };
    struct Result {
        std::map<Uuid, Placed> ideas;      // every shown idea
        std::map<Uuid, Uuid>   focus_of;   // scope -> the focus used there ("" scope = top level)
        int                    overlaps = 0;   // pairs still overlapping after relax (pins can force them)
    };

    static Result run(const Map& m, const Options& o);

    // s011 (M7) -- the same levels without the positions, for views that list
    // rather than place (the Outline, the Board). One source for the scope,
    // filter, lifted-thread and focus rules: graph() runs the very code run()
    // does, and stops before the shells.
    struct Level {
        std::vector<Uuid>                       nodes;   // shown members, creation order
        std::map<Uuid, std::map<Uuid, double>>  adj;     // lifted threads, weights summed
        Uuid                                    focus;   // the level's focus (pick_focus)
        std::vector<std::vector<Uuid>>          comps;   // connected clusters; the focus's first, then creation order
        std::vector<Uuid>                       roots;   // one per cluster: the focus, then each one's own pick
    };
    struct Graph {
        std::map<Uuid, Level> levels;     // "" = top level, else a shown container
        std::map<Uuid, Uuid>  scope_of;   // shown idea -> its level
    };
    static Graph graph(const Map& m, const ViewId& view, const Uuid& focus = {});

    // ── pieces, public so the selftest can hold them to account ─────────────
    static std::vector<Vec3> fibonacci(int n);                                // _shells: n unit vectors, evenly spread
    static Vec3 mix(const std::vector<std::pair<Vec3, double>>& dirs);        // _shells: weighted mix, unit length
    struct Item {                                                            // _tidy: one block to relax
        Vec3   at, target;
        Extent size;
        bool   fixed = false;
        double shell = -1;    // Sphere / Rings: keep |at| (xy for Rings) on this radius; < 0 = free
    };
    static int relax(std::vector<Item>& items, Mode mode, double gap, int iterations);   // -> overlaps left

private:
    // One container level: its shown members and the threads between them,
    // lifted (a thread to anything inside a member counts as a thread to the
    // member; parallel threads add their weights).
    struct Scope {
        Uuid                                    id;        // the container ("" = top level)
        std::vector<Uuid>                       nodes;     // members, creation order
        std::map<Uuid, std::map<Uuid, double>>  adj;       // lifted, weights summed
        std::map<Uuid, Extent>                  size;      // members' blocks (containers: their frames)
        std::map<Uuid, Vec3>                    local;     // laid out around 0
        std::map<Uuid, int>                     hop;
        std::map<Uuid, double>                  shell;     // Sphere / Rings: the radius each sits on
        Uuid                                    focus;
        Vec3                                    lo, hi;    // local content bounds (blocks included)
        int                                     overlaps = 0;   // left after its last relax
    };
    struct Ctx {
        const Map&             m;
        const Options&         o;
        std::map<Uuid, Uuid>   scope_of;   // idea -> nearest SHOWN container ("" = top level)
        std::map<Uuid, Scope>  scopes;
    };

    // Layout.cpp
    static void build_scopes(Ctx& c);
    static Uuid pick_focus(const Ctx& c, const Scope& s, const std::vector<Uuid>& among);
    static std::map<Uuid, int> hops(const Scope& s, const Uuid& from);
    static void place(Ctx& c, const Uuid& scope, const Vec3& origin, Result& r);
    static Extent extent_of(const Ctx& c, const Idea& i);
    static std::vector<std::vector<Uuid>> components(const Scope& s);   // clusters, creation order

    // Layout_shells.cpp
    static void shells(const Ctx& c, Scope& s);                              // local positions of one scope
    static void shell_component(const Ctx& c, Scope& s, const std::vector<Uuid>& comp, const Uuid& focus);
    static void pack_components(const Ctx& c, Scope& s, const std::vector<std::vector<Uuid>>& comps);
    static void unreached_shell(const Ctx& c, Scope& s, const std::vector<Uuid>& lost);

    // Layout_containers.cpp
    static std::vector<Uuid> deepest_first(const Ctx& c);
    static Extent frame_of(const Ctx& c, const Scope& s);                    // content bounds -> frame size
    static Vec3 member_offset(const Ctx& c, const Scope& s, const Vec3& local);   // local -> offset from the frame centre
};

}  // namespace noodle::model
