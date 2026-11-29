// selftest_wow -- M6 (s008): the wow pass's numbers, headless (RULES: the GL
// side stays a thin projection). Called from noodle_selftest's main().
//
//   * settle     -- 0 and 1 at the ends, overshoots a little and no more;
//   * orbit      -- ends exact, an equal-radius trip stays on its sphere, the
//                   path goes around the centre (never through it), and the
//                   degenerate cases fall back to a straight line;
//   * bloom      -- a new idea grows from its neighbour nearest the focus,
//                   the heavier thread on a tie, its container with no
//                   neighbour, the centre with neither; bloom_size 0 -> 1;
//   * drift      -- bounded by its amplitude, the same id the same float,
//                   different ids out of step, it moves;
//   * glow       -- the four levels are ordered (alpha, width, halo);
//   * pulse      -- 0..1, the bead travels away from the selected end;
//   * dof        -- sharp at the focus, softer away, capped, the near side
//                   sooner;
//   * card_spot  -- right of the block, else left, kept inside the viewport.

#include "model/CanvasGeom.hpp"
#include "model/Map.hpp"
#include "model/SpaceGeom.hpp"
#include "model/SpaceWow.hpp"
#include "model/Verbs.hpp"

#include <cmath>
#include <functional>
#include <string>

namespace m  = noodle::model;
namespace sp = noodle::model::space;
namespace cv = noodle::model::canvas;
namespace vb = noodle::model::verbs;

using Check = std::function<void(const std::string&, bool, const std::string&)>;

namespace {

struct Doc {
    m::Map        map;
    m::MapJournal j{map};
    Doc() {
        map.ids().seed(23);
        map.set_door([this] { return j.open(); });
    }
};

double len(const m::Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
m::Vec3 sub(const m::Vec3& a, const m::Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
bool near(double a, double b, double tol = 1e-9) { return std::fabs(a - b) <= tol; }
bool same(const m::Vec3& a, const m::Vec3& b, double tol = 1e-9) { return len(sub(a, b)) <= tol; }
std::string num(double v) { return std::to_string(v); }
sp::Size unit_block(const m::Idea&) { return {1.2, 0.5}; }

}  // namespace

void wow_selftest(const Check& check) {
    // ── settle ──────────────────────────────────────────────────────────────
    {
        double peak = 0, prev = 0;
        bool rises_early = true;
        for (int k = 0; k <= 1000; ++k) {
            const double v = sp::settle(k / 1000.0);
            peak = std::max(peak, v);
            if (k <= 400 && v < prev) rises_early = false;
            prev = v;
        }
        check("settle: 0 at the start, 1 at the end", sp::settle(0) == 0 && sp::settle(1) == 1, "");
        check("settle: clamped outside [0, 1]", sp::settle(-1) == 0 && sp::settle(2) == 1, "");
        check("settle: overshoots (it settles, not just stops)", peak > 1.0, num(peak));
        check("settle: by at most kSettleOvershoot", peak <= 1 + sp::kSettleOvershoot, num(peak));
        check("settle: rises without a dip on the way out", rises_early, "");
        check("settle: most of the way there by a third", sp::settle(1.0 / 3) > 0.6, num(sp::settle(1.0 / 3)));
    }

    // ── orbit paths ─────────────────────────────────────────────────────────
    {
        const m::Vec3 o{0, 0, 0}, a{3, 0, 0}, b{0, 0, 3};
        check("orbit: starts at a", same(sp::orbit_path(a, b, o, 0), a), "");
        check("orbit: ends at b", same(sp::orbit_path(a, b, o, 1), b), "");
        bool on_sphere = true;
        for (int k = 1; k < 10; ++k)
            if (!near(len(sp::orbit_path(a, b, o, k / 10.0)), 3, 1e-9)) on_sphere = false;
        check("orbit: an equal-radius trip stays on its sphere", on_sphere, "");
        const auto mid = sp::orbit_path(a, b, o, 0.5);
        check("orbit: halfway is halfway round", near(mid.x, mid.z) && mid.x > 2, num(mid.x));
        const auto lin = sp::lerp(a, b, 0.5);
        check("orbit: goes around, farther out than the chord", len(mid) > len(lin) + 0.5, num(len(mid)) + " vs " + num(len(lin)));
        const auto grow = sp::orbit_path({2, 0, 0}, {0, 4, 0}, o, 0.5);
        check("orbit: the distance from the centre eases between the two", near(len(grow), 3, 1e-9), num(len(grow)));
        const m::Vec3 c{1, 1, 1};
        const auto off = sp::orbit_path({4, 1, 1}, {1, 1, 4}, c, 0.5);
        check("orbit: around any centre", near(len(sub(off, c)), 3, 1e-9), num(len(sub(off, c))));
        check("orbit: from the centre itself -> a straight line",
              same(sp::orbit_path(o, b, o, 0.25), sp::lerp(o, b, 0.25)), "");
        check("orbit: straight through the centre -> a straight line",
              same(sp::orbit_path({-3, 0, 0}, a, o, 0.25), sp::lerp({-3, 0, 0}, a, 0.25)), "");
        check("orbit: the same direction -> a straight line",
              same(sp::orbit_path({1, 0, 0}, a, o, 0.5), {2, 0, 0}), "");
        const auto over = sp::orbit_path(a, b, o, 1.04);
        check("orbit: the overshoot carries a little past b", over.x < 0 && near(len(over), 3, 1e-9), num(over.x));
    }

    // ── bloom: where a new idea grows from ──────────────────────────────────
    {
        Doc d;
        const auto core = vb::add_idea(d.j, d.map, {.title = "Core", .kind = m::Kind::Core});
        const auto near1 = vb::add_idea(d.j, d.map, {.title = "Near", .from = core});
        const auto far2 = vb::add_idea(d.j, d.map, {.title = "Far", .from = near1});
        const auto fresh = vb::add_idea(d.j, d.map, {.title = "Fresh", .from = far2});
        vb::add_thread(d.j, d.map, fresh, near1);
        d.map.set_focus(core);
        auto s = sp::arrange(d.map, sp::Mode::Sphere, unit_block);
        check("bloom: grows from the neighbour nearest the focus",
              sp::bloom_parent(d.map, s, fresh) == near1, d.map.idea(sp::bloom_parent(d.map, s, fresh)) ? d.map.idea(sp::bloom_parent(d.map, s, fresh))->title : "none");
        check("bloom: a first child grows from the core", sp::bloom_parent(d.map, s, near1) == core, "");

        const auto twin_a = vb::add_idea(d.j, d.map, {.title = "A", .from = core});
        const auto twin_b = vb::add_idea(d.j, d.map, {.title = "B", .from = core});
        const auto kid = vb::add_idea(d.j, d.map, {.title = "Kid", .from = twin_a, .weight = 0.5});
        const auto tb = vb::add_thread(d.j, d.map, kid, twin_b);
        vb::set_weight(d.j, d.map, tb, 3);
        s = sp::arrange(d.map, sp::Mode::Sphere, unit_block);
        check("bloom: a tie on hop goes to the heavier thread", sp::bloom_parent(d.map, s, kid) == twin_b, "");

        const auto box = vb::add_idea(d.j, d.map, {.title = "Box", .from = core, .kind = m::Kind::Container});
        const auto alone = vb::add_idea(d.j, d.map, {.title = "Alone", .container = box});
        s = sp::arrange(d.map, sp::Mode::Sphere, unit_block);
        check("bloom: no neighbour -> its container", sp::bloom_parent(d.map, s, alone) == box, "");
        const auto island = vb::add_idea(d.j, d.map, {.title = "Island", .container = std::string{}});
        s = sp::arrange(d.map, sp::Mode::Sphere, unit_block);
        check("bloom: neither -> the centre (\"\")", sp::bloom_parent(d.map, s, island).empty(), "");
        check("bloom: size 0 at the start, 1 at the end", sp::bloom_size(0) == 0 && sp::bloom_size(1) == 1, "");
        check("bloom: size never below 0", sp::bloom_size(-0.5) == 0, "");
        check("bloom: size opens out past 1 a little before it rests", sp::bloom_size(0.8) > 1, num(sp::bloom_size(0.8)));
    }

    // ── drift ───────────────────────────────────────────────────────────────
    {
        bool bounded = true, moves = false;
        const std::string id1 = "0b9d6f1e-aaaa-4000-8000-000000000001", id2 = "77c1d2e3-bbbb-4000-8000-000000000002";
        const auto first = sp::drift(id1, 0);
        for (int k = 0; k < 400; ++k) {
            const auto v = sp::drift(id1, k * 0.05);
            if (len(v) > sp::kDriftAmplitude + 1e-12) bounded = false;
            if (!same(v, first, 1e-4)) moves = true;
        }
        check("drift: never farther than its amplitude", bounded, "");
        check("drift: it moves", moves, "");
        check("drift: the same id floats the same way", same(sp::drift(id1, 3.3), sp::drift(id1, 3.3)), "");
        check("drift: two ideas float out of step", !same(sp::drift(id1, 3.3), sp::drift(id2, 3.3), 1e-6), "");
        check("drift: amplitude 0 -> still", same(sp::drift(id1, 2, 0), {0, 0, 0}), "");
    }

    // ── thread glow + the select pulse ──────────────────────────────────────
    {
        const auto dim = sp::thread_glow(sp::Glow::Dimmed), idle = sp::thread_glow(sp::Glow::Idle);
        const auto hov = sp::thread_glow(sp::Glow::Hover), sel = sp::thread_glow(sp::Glow::Select);
        check("glow: alpha rises dimmed < idle < hover < select",
              dim.alpha < idle.alpha && idle.alpha < hov.alpha && hov.alpha < sel.alpha, "");
        check("glow: halo rises with it", dim.halo < idle.halo && idle.halo < hov.halo && hov.halo < sel.halo, "");
        check("glow: hover and select are wider, idle is the weight's own",
              idle.width == 1 && hov.width > 1 && sel.width > hov.width, "");
        check("glow: everything within 0..1 (alpha, halo)", sel.alpha <= 1 && sel.halo <= 1 && dim.alpha > 0, "");

        bool in_range = true;
        for (int i = 0; i <= 20; ++i)
            for (int k = 0; k <= 32; ++k) {
                const double p = sp::pulse(i / 20.0, k * 0.05);
                if (p < 0 || p > 1) in_range = false;
            }
        check("pulse: 0..1", in_range, "");
        // Where the bead is brightest at two moments: it moves away from s = 0.
        auto peak_at = [](double t) {
            double best = -1, at = 0;
            for (int i = 0; i <= 200; ++i)
                if (const double p = sp::pulse(i / 200.0, t); p > best) { best = p; at = i / 200.0; }
            return at;
        };
        const double t1 = sp::kPulsePeriod * 0.3, t2 = sp::kPulsePeriod * 0.6;
        check("pulse: the bead runs away from the selected end", peak_at(t2) > peak_at(t1) + 0.2,
              num(peak_at(t1)) + " -> " + num(peak_at(t2)));
        check("pulse: periodic", near(sp::pulse(0.4, 0.7), sp::pulse(0.4, 0.7 + sp::kPulsePeriod), 1e-9), "");
        check("pulse: off the ribbon between beads", sp::pulse(0.5, 0) < 0.01, num(sp::pulse(0.5, 0)));
    }

    // ── depth of field ──────────────────────────────────────────────────────
    {
        const double f = 12;
        check("dof: sharp at the focus", sp::dof_blur(f, f) == 0, "");
        check("dof: sharp within the band", sp::dof_blur(f * (1 + sp::kDofBand * 0.9), f) == 0, "");
        check("dof: softer farther behind", sp::dof_blur(f * 1.6, f) > sp::dof_blur(f * 1.3, f) &&
                                             sp::dof_blur(f * 1.3, f) > 0, num(sp::dof_blur(f * 1.3, f)));
        check("dof: capped at kDofMax", near(sp::dof_blur(f * 10, f), sp::kDofMax), num(sp::dof_blur(f * 10, f)));
        check("dof: the near side softens sooner", sp::dof_blur(f * 0.6, f) > sp::dof_blur(f * 1.4, f), "");
        check("dof: no focus depth -> sharp", sp::dof_blur(5, 0) == 0, "");
    }

    // ── the hint card's spot (both views) ───────────────────────────────────
    {
        const cv::Rect blk{100, 100, 80, 40};
        const auto r = cv::card_spot(blk, 200, 120, 1000, 800);
        check("card: to the right of the block, 14 px off, top-aligned",
              near(r.x, 194) && near(r.y, 100) && near(r.w, 200) && near(r.h, 120), num(r.x));
        const auto l = cv::card_spot({850, 100, 80, 40}, 200, 120, 1000, 800);
        check("card: no room on the right -> the left", near(l.x, 850 - 14 - 200), num(l.x));
        const auto low = cv::card_spot({100, 760, 80, 40}, 200, 120, 1000, 800);
        check("card: kept inside the bottom edge", near(low.y, 800 - 120 - 8), num(low.y));
        const auto tiny = cv::card_spot({5, -50, 10, 10}, 300, 200, 200, 100);
        check("card: a viewport smaller than the card -> pinned to the corner", near(tiny.x, 8) && near(tiny.y, 8), "");
    }
}
