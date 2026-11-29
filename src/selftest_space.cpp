// selftest_space -- M4: the Space view's geometry, headless (RULES: "the GL
// side stays a thin projection of already-tested positions"). Called from
// noodle_selftest's main().
//
//   * arrange   -- Sphere: the focus at the centre, every idea placed, hop =
//                  shell; Rings: rings recede (z < 0), deeper is farther;
//                  ribbons for shown threads only; the HSV example arranges;
//   * refocus   -- R4.5: a new focus is the new centre;
//   * curves    -- the lifted control point bows away from the focus;
//   * camera    -- yaw 0 pitch 0 looks down -z; the basis is orthonormal;
//                  fit_distance sees the whole sphere;
//   * picking   -- a ray through a block hits it, a miss is "", the nearer of
//                  two wins, a container is hit when no block is;
//   * look      -- fade by hop, ease ends at 0 and 1.
//
// M5 (s007), containers in space:
//   * scopes    -- path() is the breadcrumb (outermost first), inside() is
//                  strict and "" holds everything, frame() takes in every
//                  member, leaves() past kLeaveFactor fitted distances;
//   * picking   -- the predicate skips what may not be hit;
//   * LOD       -- screen_px halves with twice the depth, the ramps are
//                  monotone and clamped, dot + face = 1, notes only close,
//                  a container's members only when it is big enough;
//   * swing     -- yaw_away() puts the eye on the far side of the new centre.

#include "model/Examples.hpp"
#include "model/Map.hpp"
#include "model/SpaceGeom.hpp"
#include "model/Verbs.hpp"

#include <cmath>
#include <functional>
#include <string>

namespace m  = noodle::model;
namespace sp = noodle::model::space;
namespace vb = noodle::model::verbs;

using Check = std::function<void(const std::string&, bool, const std::string&)>;

namespace {

struct Doc {
    m::Map        map;
    m::MapJournal j{map};
    Doc() {
        map.ids().seed(11);
        map.set_door([this] { return j.open(); });
    }
};

double len(const m::Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
double dot(const m::Vec3& a, const m::Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
m::Vec3 sub(const m::Vec3& a, const m::Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
bool near(double a, double b, double tol = 1e-6) { return std::fabs(a - b) <= tol; }
std::string num(double v) { return std::to_string(v); }
sp::Size unit_block(const m::Idea& i) { return i.kind == m::Kind::Core ? sp::Size{1.2, 1.2} : sp::Size{1.4, 0.5}; }

}  // namespace

void space_selftest(const Check& check) {
    // ── arrange: Sphere ─────────────────────────────────────────────────────
    Doc d;
    const auto core = vb::add_idea(d.j, d.map, {.title = "Colour", .kind = m::Kind::Core});
    const auto red  = vb::add_idea(d.j, d.map, {.title = "Red", .from = core});
    const auto grn  = vb::add_idea(d.j, d.map, {.title = "Green", .from = core});
    const auto blu  = vb::add_idea(d.j, d.map, {.title = "Blue", .from = core});
    const auto pink = vb::add_idea(d.j, d.map, {.title = "Pink", .from = red});
    const auto lone = vb::add_idea(d.j, d.map, {.title = "Aside"});
    {
        const auto s = sp::arrange(d.map, sp::Mode::Sphere, unit_block);
        check("space: every idea is placed", s.blocks.size() == 6 && s.order.size() == 6, num(s.blocks.size()));
        check("space: the focus is the core, at the centre",
              s.focus == core && len(s.blocks.at(core).at) < 1e-9, s.focus);
        check("space: shell 1 is hop 1, its child hop 2",
              s.blocks.at(red).hop == 1 && s.blocks.at(pink).hop == 2, "");
        check("space: hop 2 sits farther out than hop 1",
              len(s.blocks.at(pink).at) > len(s.blocks.at(red).at) + 0.5, num(len(s.blocks.at(pink).at)));
        check("space: unreached is hop -1, beyond everything reached (R4.6)",
              s.blocks.at(lone).hop == -1 && len(s.blocks.at(lone).at) > len(s.blocks.at(pink).at), "");
        check("space: one ribbon per thread", s.ribbons.size() == 4, num(s.ribbons.size()));
        bool ends = true;
        for (const auto& r : s.ribbons) ends = ends && r.pa == s.blocks.at(r.a).at && r.pb == s.blocks.at(r.b).at;
        check("space: ribbon ends are the blocks' centres", ends, "");
        double far = 0;
        for (const auto& [id, b] : s.blocks) far = std::max(far, len(b.at) + b.radius());
        check("space: the scene radius reaches the farthest edge", near(s.radius, far), num(s.radius));
        check("space: the same map arranges the same way",
              sp::arrange(d.map, sp::Mode::Sphere, unit_block).blocks.at(pink).at == s.blocks.at(pink).at, "");
        check("space: a null size function still arranges", sp::arrange(d.map, sp::Mode::Sphere, {}).blocks.size() == 6, "");
    }

    // ── arrange: Rings ──────────────────────────────────────────────────────
    {
        const auto s = sp::arrange(d.map, sp::Mode::Rings, unit_block);
        check("rings: the focus ring is at z = 0", near(s.blocks.at(core).at.z, 0), num(s.blocks.at(core).at.z));
        check("rings: ring 1 recedes (z < 0)", s.blocks.at(grn).at.z < -1, num(s.blocks.at(grn).at.z));
        check("rings: ring 2 is deeper than ring 1", s.blocks.at(pink).at.z < s.blocks.at(blu).at.z - 1, "");
        check("rings: Rings and Sphere use their own views",
              sp::view_of(sp::Mode::Rings) == m::views::kRings && sp::view_of(sp::Mode::Sphere) == m::views::kSphere, "");
    }

    // ── filter + container ribbons ──────────────────────────────────────────
    {
        Doc e;
        const auto c = vb::add_idea(e.j, e.map, {.title = "Core", .kind = m::Kind::Core});
        const auto box = vb::add_idea(e.j, e.map, {.title = "Box", .from = c, .kind = m::Kind::Container});
        const auto in = vb::add_idea(e.j, e.map, {.title = "Inside", .container = box});
        vb::add_thread(e.j, e.map, box, in, 1);
        const auto aside = vb::add_idea(e.j, e.map, {.title = "Note", .from = c, .kind = m::Kind::Embellishment});
        auto s = sp::arrange(e.map, sp::Mode::Sphere, unit_block);
        check("space: a container's member is placed, scoped to it",
              s.blocks.contains(in) && s.blocks.at(in).scope == box && s.blocks.at(box).container, "");
        check("space: a member sits inside its container's sphere",
              len(sub(s.blocks.at(in).at, s.blocks.at(box).at)) < s.blocks.at(box).radius(), "");
        bool own = false;
        for (const auto& r : s.ribbons) own = own || (r.a == box && r.b == in) || (r.a == in && r.b == box);
        check("space: no ribbon from a container to its own member", !own, "");
        e.map.view_mut(m::views::kSphere).filter.hidden.insert(m::Kind::Embellishment);
        s = sp::arrange(e.map, sp::Mode::Sphere, unit_block);
        bool to_hidden = false;
        for (const auto& r : s.ribbons) to_hidden = to_hidden || r.a == aside || r.b == aside;
        check("space: the sphere view's filter hides, with its threads", !s.blocks.contains(aside) && !to_hidden, "");
    }

    // ── refocus (R4.5) ──────────────────────────────────────────────────────
    {
        d.map.set_focus(red);
        const auto s = sp::arrange(d.map, sp::Mode::Sphere, unit_block);
        check("refocus: the new focus is the centre", s.focus == red && len(s.blocks.at(red).at) < 1e-9, "");
        check("refocus: the old core is now hop 1", s.blocks.at(core).hop == 1, "");
        check("refocus: Green is now hop 2", s.blocks.at(grn).hop == 2, "");
        d.map.set_focus("");
    }

    // ── curves ──────────────────────────────────────────────────────────────
    {
        const m::Vec3 a{4, 0, 0}, b{0, 4, 0};
        const auto c = sp::lift(a, b);
        const m::Vec3 mid{2, 2, 0};
        check("curve: the control point bows away from the focus", len(c) > len(mid) + 0.5, num(len(c)));
        check("curve: it passes through both ends",
              sp::on_curve(a, c, b, 0) == a && sp::on_curve(a, c, b, 1) == b, "");
        const auto t = sp::lift({-3, 0, 0}, {3, 0, 0});
        check("curve: through the centre it still bows (sideways)", len(t) > 0.5, num(len(t)));
    }

    // ── camera ──────────────────────────────────────────────────────────────
    {
        m::Camera cam;
        cam.distance = 10;
        const auto e = sp::eye(cam);
        check("camera: yaw 0, pitch 0 stands on +z", near(e.x, 0) && near(e.y, 0) && near(e.z, 10), "");
        const auto b = sp::basis(cam);
        check("camera: it looks down -z, right is +x, up is +y",
              near(b.forward.z, -1) && near(b.right.x, 1) && near(b.up.y, 1), "");
        cam.yaw = 0.7;
        cam.pitch = 0.4;
        cam.target = {1, 2, 3};
        const auto q = sp::basis(cam);
        check("camera: the basis stays orthonormal when turned",
              near(dot(q.forward, q.right), 0) && near(dot(q.forward, q.up), 0) && near(dot(q.right, q.up), 0) &&
              near(len(q.forward), 1) && near(len(q.right), 1) && near(len(q.up), 1), "");
        check("camera: the eye is `distance` from the target", near(len(sub(sp::eye(cam), cam.target)), 10), "");
        check("camera: pitch up raises the eye", sp::eye(cam).y > cam.target.y, "");
        const double fov = 45 * 3.14159265358979 / 180;
        const double dd = sp::fit_distance(10, fov, 1.6);
        check("camera: fit stands back far enough for the sphere",
              10 / dd <= std::sin(fov / 2) + 1e-9, num(dd));
        check("camera: a narrow window stands back farther",
              sp::fit_distance(10, fov, 0.5) > dd, num(sp::fit_distance(10, fov, 0.5)));
        check("camera: fit is clamped", sp::fit_distance(1e6, fov, 1) <= sp::kMaxDistance &&
              sp::fit_distance(0, fov, 1) >= sp::kMinDistance, "");
    }

    // ── picking ─────────────────────────────────────────────────────────────
    {
        sp::Scene s;
        s.blocks["near"] = {.at = {0, 0, 2}, .w = 2, .h = 1};
        s.blocks["far"]  = {.at = {0, 0, -2}, .w = 2, .h = 1};
        s.blocks["side"] = {.at = {5, 0, 0}, .w = 2, .h = 1};
        s.blocks["box"]  = {.at = {-6, 0, 0}, .w = 4, .h = 4, .container = true};
        s.blocks["in"]   = {.at = {-6, 0, 0}, .w = 1, .h = 0.5, .scope = "box"};
        m::Camera cam;
        cam.distance = 20;
        const auto b = sp::basis(cam);
        const auto o = sp::eye(cam);
        check("pick: straight ahead hits the nearer of two", sp::pick(s, o, b.forward, b) == "near", "");
        const auto dir = [&](const m::Vec3& p) { auto v = sub(p, o); const double l = len(v); return m::Vec3{v.x / l, v.y / l, v.z / l}; };
        check("pick: a ray to the side block hits it", sp::pick(s, o, dir({5.9, 0.4, 0}), b) == "side", "");
        check("pick: just past its edge misses", sp::pick(s, o, dir({6.2, 0, 0}), b).empty(), "");
        check("pick: a block inside a container beats the container", sp::pick(s, o, dir({-6, 0, 0}), b) == "in", "");
        check("pick: the container's sphere, off its member", sp::pick(s, o, dir({-6, 1.5, 0}), b) == "box", "");
        check("pick: nothing behind the eye", sp::pick(s, o, {0, 0, 1}, b).empty(), "");
    }

    // ── look ────────────────────────────────────────────────────────────────
    check("look: the focus is fully opaque, deeper fades, unreached faintest",
          sp::fade(0) == 1 && sp::fade(2) < sp::fade(1) && sp::fade(-1) < sp::fade(9), "");
    check("look: ease runs 0 -> 1 and is clamped",
          sp::ease(0) == 0 && sp::ease(1) == 1 && sp::ease(2) == 1 && sp::ease(0.5) > 0.5, "");

    // ── the HSV example in space ────────────────────────────────────────────
    {
        m::Map hsv;
        m::examples::build_hsv(hsv);
        const auto s = sp::arrange(hsv, sp::Mode::Sphere, unit_block);
        check("hsv: every idea is placed in the sphere", s.blocks.size() == hsv.idea_count(), num(s.blocks.size()));
        bool finite = true;
        for (const auto& [id, b] : s.blocks) finite = finite && std::isfinite(b.at.x) && std::isfinite(b.at.y) && std::isfinite(b.at.z);
        check("hsv: every position is finite", finite, "");
        check("hsv: the HSV core is the centre", s.focus == hsv.focus() && len(s.blocks.at(s.focus).at) < 1e-9, "");
        check("hsv: ribbons drawn", !s.ribbons.empty(), num(s.ribbons.size()));
        const auto r = sp::arrange(hsv, sp::Mode::Rings, unit_block);
        check("hsv: arranges in Rings too", r.blocks.size() == hsv.idea_count(), "");
    }

    // ── M5: scopes (containers in space) ────────────────────────────────────
    {
        Doc e;
        const auto c = vb::add_idea(e.j, e.map, {.title = "Core", .kind = m::Kind::Core});
        const auto outer = vb::add_idea(e.j, e.map, {.title = "Outer", .from = c, .kind = m::Kind::Container});
        const auto inner = vb::add_idea(e.j, e.map, {.title = "Inner", .container = outer, .kind = m::Kind::Container});
        const auto a = vb::add_idea(e.j, e.map, {.title = "A", .container = inner});
        const auto b = vb::add_idea(e.j, e.map, {.title = "B", .container = inner});
        vb::add_thread(e.j, e.map, a, b, 1);
        const auto loose = vb::add_idea(e.j, e.map, {.title = "Loose", .container = outer});
        const auto p = sp::path(e.map, inner);
        check("scope: the breadcrumb runs outermost -> the scope",
              p.size() == 2 && p[0] == outer && p[1] == inner, num(p.size()));
        check("scope: the top level and a non-container have no path",
              sp::path(e.map, "").empty() && sp::path(e.map, a).empty(), "");
        check("scope: a member is inside, at any depth",
              sp::inside(e.map, a, inner) && sp::inside(e.map, a, outer) && sp::inside(e.map, loose, outer), "");
        check("scope: the container is not inside itself, nor its sibling",
              !sp::inside(e.map, inner, inner) && !sp::inside(e.map, loose, inner) && !sp::inside(e.map, c, outer), "");
        check("scope: everything is inside the whole map", sp::inside(e.map, c, "") && sp::inside(e.map, a, ""), "");
        for (auto mode : {sp::Mode::Sphere, sp::Mode::Rings}) {
            const auto s = sp::arrange(e.map, mode, unit_block);
            const auto f = sp::frame(e.map, s, inner);
            bool holds = true;
            for (const auto& id : {a, b})
                holds = holds && len(sub(s.blocks.at(id).at, f.centre)) + s.blocks.at(id).radius() <= f.radius + 1e-9;
            const std::string tag = mode == sp::Mode::Rings ? " (Rings)" : " (Sphere)";
            check("scope: the frame is centred on the container" + tag, f.centre == s.blocks.at(inner).at, "");
            check("scope: the frame holds every member" + tag, holds && f.radius >= s.blocks.at(inner).radius(), num(f.radius));
            check("scope: the whole map's frame is the scene" + tag, near(sp::frame(e.map, s, "").radius, s.radius), "");
        }
        check("scope: scrolling out leaves only past the factor",
              !sp::leaves(10, 10) && !sp::leaves(10 * sp::kLeaveFactor, 10) && sp::leaves(10 * sp::kLeaveFactor + 0.01, 10), "");
        check("scope: the outer world is faint, not gone", sp::kOutsideFade > 0.05 && sp::kOutsideFade < 0.4, "");

    }
    {
        // Picking with a predicate: a block inside a container inside another.
        sp::Scene s;
        s.blocks["outer"] = {.at = {0, 0, 0}, .w = 8, .h = 8, .container = true};
        s.blocks["inner"] = {.at = {0, 0, 0}, .w = 4, .h = 4, .container = true, .scope = "outer"};
        s.blocks["a"]     = {.at = {0, 0, 0}, .w = 1, .h = 0.5, .scope = "inner"};
        s.blocks["b"]     = {.at = {1.2, 0, 0}, .w = 1, .h = 0.5, .scope = "inner"};
        m::Camera cam;
        cam.distance = 20;
        const auto bs = sp::basis(cam);
        const auto o = sp::eye(cam);
        check("pick: no predicate -> the block straight ahead", sp::pick(s, o, bs.forward, bs) == "a", "");
        check("pick: refuse it -> the innermost container", sp::pick(s, o, bs.forward, bs, [](const m::Uuid& id) { return id != "a"; }) == "inner", "");
        check("pick: refuse the inner level -> the outer container",
              sp::pick(s, o, bs.forward, bs, [](const m::Uuid& id) { return id == "outer" || id == "b"; }) == "outer", "");
        check("pick: refuse everything -> nothing", sp::pick(s, o, bs.forward, bs, [](const m::Uuid&) { return false; }).empty(), "");
    }

    // ── M5: level of detail (R3.6) ──────────────────────────────────────────
    {
        const double fov = 45 * 3.14159265358979 / 180;
        const double p1 = sp::screen_px(1, 10, fov, 800), p2 = sp::screen_px(1, 20, fov, 800);
        check("lod: twice as far is half as tall on screen", near(p1, 2 * p2), num(p1));
        check("lod: a unit at the fit distance of a unit sphere fills about the view",
              sp::screen_px(2, 1 / std::sin(fov / 2), fov, 800) > 600, "");
        check("lod: behind the eye counts as huge", sp::screen_px(1, 0, fov, 800) > 1e6, "");
        check("lod: ramp is clamped and smooth",
              sp::ramp(10, 20, 0) == 0 && sp::ramp(10, 20, 30) == 1 && near(sp::ramp(10, 20, 15), 0.5), "");
        bool mono = true;
        double last = -1;
        for (double x = 0; x < 200; x += 0.5) { const double v = sp::block_lod(x).face; mono = mono && v >= last; last = v; }
        check("lod: the face only grows with size", mono, "");
        const auto far = sp::block_lod(2), mid = sp::block_lod(30), close = sp::block_lod(200);
        check("lod: far is a dot", far.dot == 1 && far.face == 0 && far.notes == 0, "");
        check("lod: middle is the face, no notes", mid.face == 1 && mid.dot == 0 && mid.notes == 0, "");
        check("lod: close is the face and its notes", close.face == 1 && close.notes == 1, "");
        bool sum = true;
        for (double x = 0; x < 30; x += 0.25) { const auto l = sp::block_lod(x); sum = sum && near(l.dot + l.face, 1); }
        check("lod: dot and face cross-fade (they add to 1)", sum, "");
        check("lod: a small container shows its banner only",
              sp::members_shown(20) == 0 && sp::members_shown(500) == 1, "");
        check("lod: the levels are ordered (dot < notes, members ramp sane)",
              sp::kDotPx[1] < sp::kNotesPx[0] && sp::kMembersPx[0] < sp::kMembersPx[1], "");
    }

    // ── M5: the camera swings to the far side after a refocus (space.md #7) ─
    {
        d.map.set_focus(red);
        const auto s = sp::arrange(d.map, sp::Mode::Sphere, unit_block);
        const auto old = s.blocks.at(core).at;
        m::Camera cam;
        cam.distance = 12;
        cam.yaw = sp::yaw_away(old);
        const auto e = sp::eye(cam);
        check("swing: the old core is on the far side of the new centre",
              e.x * old.x + e.z * old.z < 0, num(cam.yaw));
        const double sw = sp::swing_yaw(old, 0);   // the eye starts on +z
        m::Camera c2;
        c2.distance = 12;
        c2.yaw = sw;
        const auto e2 = sp::eye(c2);
        check("swing: the view's yaw also puts the old core behind",
              (old.x * std::sin(0.0) + old.z * std::cos(0.0) <= 0) ? sw == 0 : e2.x * old.x + e2.z * old.z < 0, num(sw));
        check("swing: already behind -> no turn", sp::swing_yaw({0, 0, -3}, 0) == 0, "");
        check("swing: in front -> turned aside of straight behind",
              near(std::fabs(std::remainder(sp::swing_yaw({0, 0, 3}, 0) - 3.14159265358979, 2 * 3.14159265358979)), sp::kSwingAside), "");
        check("swing: a point straight above leaves the yaw alone", sp::yaw_away({0, 5, 0}) == 0, "");
        check("swing: from +z the eye goes to -z", near(std::fabs(sp::yaw_away({0, 0, 4})), 3.14159265358979, 1e-9), "");
        d.map.set_focus("");
    }
}
