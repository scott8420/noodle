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
}
