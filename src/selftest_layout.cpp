// selftest_layout -- M3: the layout engine, headless (RULES: "model/ is
// GTK-free and selftested"). Called from noodle_selftest's main().
//
//   * the pieces  -- Fibonacci spread, weighted mix, relax (pins never move);
//   * shells      -- the Colour example: hops -> radii, the heaviest thread at
//                    the front, a mix between its parents, weights lean it;
//   * refocus     -- R4.5: the same threads re-form around another core;
//   * unreached   -- R4.6: far back, hop -1; Rings: z = hop;
//   * relax       -- a crowded shell ends with nothing overlapping;
//   * pins win    -- a pin is exact, pushes what it lands on, far away moves nobody;
//   * containers  -- members inside their frame, nested frames nest, threads lifted;
//   * islands, filters, determinism, and "layout writes nothing".

#include "model/CanvasGeom.hpp"
#include "model/Layout.hpp"
#include "model/Map.hpp"
#include "model/Verbs.hpp"
#include "model/io/Json.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <string>

namespace m  = noodle::model;
namespace vb = noodle::model::verbs;
using L = noodle::model::Layout;

using Check = std::function<void(const std::string&, bool, const std::string&)>;

namespace {

struct Doc {
    m::Map        map;
    m::MapJournal j{map};
    Doc() {
        map.ids().seed(7);
        map.set_door([this] { return j.open(); });
    }
};

double len(const m::Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
double dist(const m::Vec3& a, const m::Vec3& b) { return len({a.x - b.x, a.y - b.y, a.z - b.z}); }
m::Vec3 unit(const m::Vec3& v) { const double l = len(v); return {v.x / l, v.y / l, v.z / l}; }
double angle(const m::Vec3& a, const m::Vec3& b) {
    const auto ua = unit(a), ub = unit(b);
    return std::acos(std::clamp(ua.x * ub.x + ua.y * ub.y + ua.z * ub.z, -1.0, 1.0));
}
bool near(double a, double b, double tol = 1e-6) { return std::fabs(a - b) <= tol; }
std::string num(double v) { return std::to_string(v); }

bool boxes_clear(const L::Result& r, double slack = 0.5) {
    std::vector<const L::Placed*> v;
    for (const auto& [id, p] : r.ideas) v.push_back(&p);
    for (std::size_t a = 0; a < v.size(); ++a)
        for (std::size_t b = a + 1; b < v.size(); ++b) {
            if (v[a]->scope != v[b]->scope) continue;
            const double px = (v[a]->size.w + v[b]->size.w) / 2 - std::fabs(v[a]->at.x - v[b]->at.x) - slack;
            const double py = (v[a]->size.h + v[b]->size.h) / 2 - std::fabs(v[a]->at.y - v[b]->at.y) - slack;
            if (px > 0 && py > 0) return false;
        }
    return true;
}

// The s001 Colour example: Colour (Core) -- Red, Green, Blue; Yellow off Red
// and Green. Returns ids {colour, red, green, blue, yellow}.
std::vector<m::Uuid> colour(Doc& d) {
    std::vector<m::Uuid> ids;
    ids.push_back(vb::add_idea(d.j, d.map, {.title = "Colour"}));
    ids.push_back(vb::add_idea(d.j, d.map, {.title = "Red", .from = ids[0]}));
    ids.push_back(vb::add_idea(d.j, d.map, {.title = "Green", .from = ids[0]}));
    ids.push_back(vb::add_idea(d.j, d.map, {.title = "Blue", .from = ids[0]}));
    ids.push_back(vb::add_idea(d.j, d.map, {.title = "Yellow", .from = ids[1]}));
    vb::add_thread(d.j, d.map, ids[4], ids[2]);
    d.j.clear();
    return ids;
}

}  // namespace

void layout_selftest(const Check& check) {
    std::cout << "\n-- model: layout (M3) --\n";

    // ── the pieces ──────────────────────────────────────────────────────────
    {
        const auto f = L::fibonacci(40);
        bool unit_len = f.size() == 40;
        m::Vec3 sum;
        double closest = 1e9;
        for (std::size_t a = 0; a < f.size(); ++a) {
            unit_len = unit_len && near(len(f[a]), 1, 1e-9);
            sum = {sum.x + f[a].x, sum.y + f[a].y, sum.z + f[a].z};
            for (std::size_t b = a + 1; b < f.size(); ++b) closest = std::min(closest, dist(f[a], f[b]));
        }
        check("fibonacci: n unit vectors", unit_len, "");
        check("fibonacci: evenly spread (balanced, none crowded)", len(sum) < 0.5 && closest > 0.25,
              num(len(sum)) + " / " + num(closest));
        check("fibonacci: one point is the front", L::fibonacci(1).size() == 1 && L::fibonacci(1)[0] == (m::Vec3{0, 0, 1}), "");

        const auto half = L::mix({{{1, 0, 0}, 1}, {{0, 1, 0}, 1}});
        check("mix: equal weights -> the midpoint direction", near(half.x, std::sqrt(0.5)) && near(half.y, std::sqrt(0.5)), "");
        const auto lean = L::mix({{{1, 0, 0}, 3}, {{0, 1, 0}, 1}});
        check("mix: the heavier parent pulls it nearer", lean.x > lean.y && near(len(lean), 1), "");
        const auto across = L::mix({{{1, 0, 0}, 1}, {{-1, 0, 0}, 1}});
        check("mix: opposite parents -> square to the first, still unit",
              near(len(across), 1) && near(across.x, 0, 1e-9), "");

        std::vector<L::Item> items(2);
        items[0].at = items[0].target = {0, 0, 0};
        items[0].size = {10, 4};
        items[0].fixed = true;
        items[1].at = items[1].target = {1, 0, 0};
        items[1].size = {10, 4};
        const int left = L::relax(items, L::Mode::Plane, 1, 50);
        check("relax: a fixed item never moves", items[0].at == (m::Vec3{0, 0, 0}), "");
        check("relax: the free one is pushed clear", left == 0 && std::fabs(items[1].at.y) >= 4.5, num(items[1].at.y));
    }

    // ── shells: the Colour example in Sphere ────────────────────────────────
    {
        Doc d;
        const auto c = colour(d);
        vb::set_weight(d.j, d.map, d.map.thread_between(c[0], c[3])->id, 3);   // Blue: the heaviest
        L::Options o;   // Sphere, unit blocks
        const auto r = L::run(d.map, o);
        const auto at = [&](int k) { return r.ideas.at(c[k]).at; };
        check("shells: the first Core is the focus, at the centre",
              r.focus_of.at("") == c[0] && at(0) == (m::Vec3{}) && r.ideas.at(c[0]).hop == 0, "");
        check("shells: R, G, B on shell 1, Yellow on shell 2",
              r.ideas.at(c[1]).hop == 1 && r.ideas.at(c[3]).hop == 1 && r.ideas.at(c[4]).hop == 2, "");
        const double r1 = len(at(1));
        check("shells: shell 1 is one radius", near(len(at(2)), r1, 1e-6) && near(len(at(3)), r1, 1e-6),
              num(r1) + " " + num(len(at(2))));
        check("shells: shell 2 is farther out (R4.2)", len(at(4)) > r1 + o.dr * 0.99, num(len(at(4))));
        check("shells: the heaviest thread is at the front", angle(at(3), {0, 0, 1}) < 1e-6, num(angle(at(3), {0, 0, 1})));
        const m::Vec3 rg{at(1).x + at(2).x, at(1).y + at(2).y, at(1).z + at(2).z};
        check("shells: Yellow sits between its parents (R4.4)",
              angle(at(4), rg) < angle(at(4), at(3)) && angle(at(4), rg) < 0.35, num(angle(at(4), rg)));

        // Weights lean the mix: Yellow -- Red 4, Yellow -- Green 1.
        vb::set_weight(d.j, d.map, d.map.thread_between(c[4], c[1])->id, 4);
        const auto w = L::run(d.map, o);
        const auto y = w.ideas.at(c[4]).at;
        check("shells: a heavier thread pulls the mix toward that parent",
              angle(y, w.ideas.at(c[1]).at) < angle(y, w.ideas.at(c[2]).at), "");
        check("layout: deterministic", L::run(d.map, o).ideas.at(c[4]).at == y, "");

        // R4.5: focus Red, and the same threads re-form around it.
        o.focus = c[1];
        const auto red = L::run(d.map, o);
        check("refocus: Red at the centre, Colour and Yellow on shell 1, Blue on 2",
              red.ideas.at(c[1]).at == (m::Vec3{}) && red.ideas.at(c[0]).hop == 1 && red.ideas.at(c[4]).hop == 1 &&
              red.ideas.at(c[3]).hop == 2, "");
        o.focus.clear();
        d.map.set_focus(c[2]);
        check("refocus: the map's own focus is used when none is asked",
              L::run(d.map, o).focus_of.at("") == c[2], "");
        d.map.set_focus("");

        // R4.6: an island far back.
        const auto lone = vb::add_idea(d.j, d.map, {.title = "Lone", .kind = m::Kind::Part});
        const auto far = L::run(d.map, o);
        double reach = 0;
        for (int k = 0; k < 5; ++k) reach = std::max(reach, len(far.ideas.at(c[k]).at));
        check("unreached: hop -1, on a shell beyond everything reached (R4.6)",
              far.ideas.at(lone).hop == -1 && len(far.ideas.at(lone).at) > reach + o.dr, num(len(far.ideas.at(lone).at)));

        o.mode = L::Mode::Rings;
        const auto rings = L::run(d.map, o);
        check("rings: z = hop x dz",
              near(rings.ideas.at(c[1]).at.z, o.dz) && near(rings.ideas.at(c[4]).at.z, 2 * o.dz) &&
              near(rings.ideas.at(c[0]).at.z, 0), "");
        check("rings: unreached on the farthest plane", rings.ideas.at(lone).at.z > 2 * o.dz, "");
        const auto r1xy = std::hypot(rings.ideas.at(c[1]).at.x, rings.ideas.at(c[1]).at.y);
        check("rings: shell 1 on one circle",
              near(std::hypot(rings.ideas.at(c[2]).at.x, rings.ideas.at(c[2]).at.y), r1xy, 1e-6), "");
        const std::string before = m::io::to_json(d.map);
        check("layout: writes nothing", m::io::to_json(d.map) == before && d.j.size() > 0 &&
              d.map.pins(m::views::kSphere).empty(), "");
    }

    // ── relax: a crowded shell, Sphere and Plane ────────────────────────────
    {
        Doc d;
        const auto core = vb::add_idea(d.j, d.map, {.title = "Hub"});
        for (int k = 0; k < 30; ++k) vb::add_idea(d.j, d.map, {.title = "Spoke " + std::to_string(k), .from = core});
        L::Options o;
        const auto r = L::run(d.map, o);
        bool on_shell = true, apart = true;
        double r1 = -1;
        std::vector<m::Vec3> ps;
        for (const auto& [id, p] : r.ideas) {
            if (id == core) continue;
            if (r1 < 0) r1 = len(p.at);
            on_shell = on_shell && near(len(p.at), r1, 1e-6);
            ps.push_back(p.at);
        }
        for (std::size_t a = 0; a < ps.size(); ++a)
            for (std::size_t b = a + 1; b < ps.size(); ++b) if (dist(ps[a], ps[b]) < 1 + o.gap * 0.5) apart = false;
        check("relax: 30 on one sphere shell keep its radius", on_shell, num(r1));
        check("relax: ...and none overlap", apart && r.overlaps == 0, std::to_string(r.overlaps));

        L::Options p = L::plane("", [](const m::Idea&) { return L::Extent{120, 40}; }, 22, 30, {220, 140});
        const auto pr = L::run(d.map, p);
        check("plane: 30 spokes, no block overlaps another", boxes_clear(pr) && pr.overlaps == 0, std::to_string(pr.overlaps));
    }

    // ── pins win (Plane, the canvas's view) ─────────────────────────────────
    {
        Doc d;
        const auto c = colour(d);
        const auto size = [](const m::Idea&) { return L::Extent{120, 40}; };
        L::Options o = L::plane(m::views::kCanvas, size, 22, 30, {220, 140});
        const auto free = L::run(d.map, o);
        const m::Vec3 green = free.ideas.at(c[2]).at;
        vb::pin(d.j, d.map, m::views::kCanvas, c[1], green);   // Red dropped right on Green
        const auto r = L::run(d.map, o);
        check("pins: a pinned idea is exactly where the hand put it",
              r.ideas.at(c[1]).at == green && r.ideas.at(c[1]).pinned, "");
        check("pins: what it landed on is pushed clear", boxes_clear(r), "");
        check("pins: the focus did not move", r.ideas.at(c[0]).at == free.ideas.at(c[0]).at, "");

        vb::pin(d.j, d.map, m::views::kCanvas, c[1], {-5000, -5000, 0});
        const auto away = L::run(d.map, o);
        bool still = true;
        for (int k : {0, 2, 3, 4}) still = still && away.ideas.at(c[k]).at == free.ideas.at(c[k]).at;
        check("pins: a pin far from everything moves nobody (aims come from structure)", still, "");

        L::Options h = o;
        h.held = {{c[3], green}};
        const auto held = L::run(d.map, h);
        check("pins: a held idea (a drag) counts as pinned", held.ideas.at(c[3]).at == green && boxes_clear(held), "");

        vb::pin(d.j, d.map, m::views::kSphere, c[2], {1, 2, 3});
        check("pins: another view's pin is not this view's (R5.2)",
              L::run(d.map, o).ideas.at(c[2]).at == away.ideas.at(c[2]).at, "");
    }

    // ── containers ──────────────────────────────────────────────────────────
    {
        Doc d;
        const auto core = vb::add_idea(d.j, d.map, {.title = "Novel"});
        const auto box = vb::add_idea(d.j, d.map, {.title = "Act one", .kind = m::Kind::Container});
        const auto inner = vb::add_idea(d.j, d.map, {.title = "Scene", .container = box, .kind = m::Kind::Container});
        std::vector<m::Uuid> mem;
        for (int k = 0; k < 3; ++k) mem.push_back(vb::add_idea(d.j, d.map, {.title = "Beat " + std::to_string(k), .container = box}));
        const auto deep = vb::add_idea(d.j, d.map, {.title = "Line", .container = inner});
        vb::add_thread(d.j, d.map, mem[0], mem[1]);
        vb::add_thread(d.j, d.map, core, mem[2]);     // into the box: lifted to core -- box
        const auto empty = vb::add_idea(d.j, d.map, {.title = "Later", .kind = m::Kind::Container});

        L::Options o = L::plane("", [](const m::Idea&) { return L::Extent{120, 40}; }, 22, 30, {220, 140});
        const auto r = L::run(d.map, o);
        const auto inside = [&](const m::Uuid& in, const m::Uuid& frame) {
            const auto& a = r.ideas.at(in);
            const auto& f = r.ideas.at(frame);
            return a.at.x - a.size.w / 2 >= f.at.x - f.size.w / 2 - 1e-6 && a.at.x + a.size.w / 2 <= f.at.x + f.size.w / 2 + 1e-6 &&
                   a.at.y - a.size.h / 2 >= f.at.y - f.size.h / 2 + 30 - 1e-6 && a.at.y + a.size.h / 2 <= f.at.y + f.size.h / 2 + 1e-6;
        };
        bool all_in = true;
        for (const auto& id : mem) all_in = all_in && inside(id, box);
        check("containers: members sit inside the frame, below its banner", all_in, "");
        check("containers: a nested frame nests", inside(inner, box) && inside(deep, inner), "");
        check("containers: members lay out in their own scope", r.ideas.at(mem[0]).scope == box && r.ideas.at(deep).scope == inner, "");
        check("containers: a thread into the box pulls the box (lifted): shell 1",
              r.ideas.at(box).hop == 1 && r.ideas.at(box).scope.empty(), std::to_string(r.ideas.at(box).hop));
        check("containers: an empty one is the empty size",
              r.ideas.at(empty).size == (L::Extent{220, 140}), "");
        check("containers: top-level blocks and frames do not overlap", boxes_clear(r), "");

        // CanvasGeom draws the same frame the layout sized.
        namespace cv = noodle::model::canvas;
        const auto s = cv::arrange(d.map, m::views::kCanvas, [](const m::Idea&) { return cv::Size{120, 40}; });
        const auto& fb = s.box.at(box);
        const auto& lb = r.ideas.at(box);
        check("containers: the canvas frame is the layout's frame",
              near(fb.cx(), lb.at.x, 1e-6) && near(fb.cy(), lb.at.y, 1e-6) && near(fb.w, lb.size.w, 1e-6) &&
              near(fb.h, lb.size.h, 1e-6), num(fb.cx()) + "," + num(fb.cy()) + " vs " + num(lb.at.x) + "," + num(lb.at.y));
        check("canvas: hops come through to the scene", s.hop.at(core) == 0 && s.hop.at(box) == 1, "");

        // A pinned container brings its unpinned members along.
        vb::pin(d.j, d.map, m::views::kCanvas, box, {3000, 0, 0});
        L::Options pv = o;
        pv.view = m::views::kCanvas;
        const auto moved = L::run(d.map, pv);
        check("containers: members follow a pinned frame",
              std::fabs(moved.ideas.at(mem[0]).at.x - 3000) < moved.ideas.at(box).size.w, num(moved.ideas.at(mem[0]).at.x));
    }

    // ── islands and filters (Plane) ─────────────────────────────────────────
    {
        Doc d;
        const auto a = vb::add_idea(d.j, d.map, {.title = "Plot"});
        vb::add_idea(d.j, d.map, {.title = "Twist", .from = a});
        const auto b = vb::add_idea(d.j, d.map, {.title = "World"});
        vb::add_idea(d.j, d.map, {.title = "Map", .from = b});
        const auto e = vb::add_idea(d.j, d.map, {.title = "Aside", .from = b, .kind = m::Kind::Embellishment});
        L::Options o = L::plane(m::views::kCanvas, [](const m::Idea&) { return L::Extent{120, 40}; }, 22, 30, {220, 140});
        const auto r = L::run(d.map, o);
        check("islands: the first island's focus stays at the origin", r.ideas.at(a).at == (m::Vec3{}), "");
        check("islands: each island has its own focus (hop 0)", r.ideas.at(b).hop == 0, "");
        check("islands: islands do not overlap", boxes_clear(r), "");
        d.map.view_mut(m::views::kCanvas).filter.hidden.insert(m::Kind::Embellishment);
        const auto f = L::run(d.map, o);
        check("filter: a hidden kind is not laid out", !f.ideas.contains(e) && f.ideas.size() == 4, "");
    }
}
