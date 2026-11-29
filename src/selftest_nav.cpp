// selftest_nav -- s009: Space navigation's numbers, headless (RULES: the GL
// side stays a thin projection). Called from noodle_selftest's main().
//
//   * gizmo   -- the default view is right-handed (X right, Y up, Z at you),
//                ends sorted back to front, they turn with the camera, a hit
//                takes the front-most end;
//   * snap    -- looks along each axis from the named side, keeps target and
//                distance, a second click turns round;
//   * look    -- the eye stays put, the view turns the asked way;
//   * fly     -- eye and target move together, forward is where you look;
//   * anchor  -- the distance kept when sensible, pulled in / pushed out else;
//   * hop     -- the nearest idea that way, the cone, sideways costs double,
//                nothing that way -> nothing;
//   * find    -- the jump ranking and the limit;
//   * where   -- distance and side from the anchor, the innermost container
//                the eye is in, inside the anchor or not.

#include "model/Map.hpp"
#include "model/SpaceGeom.hpp"
#include "model/SpaceNav.hpp"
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
        map.ids().seed(31);
        map.set_door([this] { return j.open(); });
    }
};

double len(const m::Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
m::Vec3 sub(const m::Vec3& a, const m::Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
bool near(double a, double b, double tol = 1e-9) { return std::fabs(a - b) <= tol; }
bool same(const m::Vec3& a, const m::Vec3& b, double tol = 1e-9) { return len(sub(a, b)) <= tol; }
std::string num(double v) { return std::to_string(v); }
std::string vec(const m::Vec3& v) { return num(v.x) + "," + num(v.y) + "," + num(v.z); }

const sp::GizmoEnd* end_of(const std::vector<sp::GizmoEnd>& e, int axis, int sign) {
    for (const auto& g : e)
        if (g.axis == axis && g.sign == sign) return &g;
    return nullptr;
}

}  // namespace

void nav_selftest(const Check& check) {
    // ── the gizmo ───────────────────────────────────────────────────────────
    {
        m::Camera c;   // yaw 0, pitch 0: from +z looking down -z
        const auto e = sp::gizmo(sp::basis(c));
        check("gizmo: six ends", e.size() == 6, num(double(e.size())));
        const auto* x = end_of(e, 0, 1);
        const auto* y = end_of(e, 1, 1);
        const auto* z = end_of(e, 2, 1);
        check("gizmo: default view, X points right", x && near(x->x, 1) && near(x->y, 0), x ? num(x->x) : "");
        check("gizmo: default view, Y points up", y && near(y->y, 1) && near(y->x, 0), y ? num(y->y) : "");
        check("gizmo: default view, Z points at you (right-handed)", z && near(z->depth, 1), z ? num(z->depth) : "");
        bool sorted = true;
        for (std::size_t k = 1; k < e.size(); ++k)
            if (e[k].depth < e[k - 1].depth) sorted = false;
        check("gizmo: ends come back to front", sorted, "");
        check("gizmo: a hit takes the front end", sp::gizmo_hit(e, 0, 0, 0.2) >= 0 && e[sp::gizmo_hit(e, 0, 0, 0.2)].depth > 0, "");
        check("gizmo: a miss is -1", sp::gizmo_hit(e, 0.7, 0.7, 0.1) == -1, "");

        c.yaw = M_PI / 2;   // from +x looking down -x
        const auto t = sp::gizmo(sp::basis(c));
        check("gizmo: turns with the camera -- from +X, X points at you", near(end_of(t, 0, 1)->depth, 1, 1e-9), num(end_of(t, 0, 1)->depth));
        check("gizmo: from +X, Z points left", near(end_of(t, 2, 1)->x, -1, 1e-9), num(end_of(t, 2, 1)->x));
        c.pitch = 1.0;
        const auto p = sp::gizmo(sp::basis(c));
        check("gizmo: from above, Y tips toward you", end_of(p, 1, 1)->depth > 0.5 && end_of(p, 1, 1)->y > 0, num(end_of(p, 1, 1)->depth));
    }

    // ── snap ────────────────────────────────────────────────────────────────
    {
        m::Camera c;
        c.target = {1, 2, 3};
        c.distance = 7;
        c.yaw = 0.3;
        c.pitch = 0.2;
        bool all = true;
        std::string bad;
        for (int a = 0; a < 3; ++a)
            for (int s : {1, -1}) {
                const auto o = sp::snap(c, a, s);
                const m::Vec3 off = sub(sp::eye(o), o.target);
                const double along = (a == 0 ? off.x : a == 1 ? off.y : off.z) * s / o.distance;
                const double need = a == 1 ? std::sin(sp::kMaxPitch) : 1.0;
                if (!near(along, need, 1e-9) || !same(o.target, c.target) || !near(o.distance, 7)) {
                    all = false;
                    bad += std::to_string(a) + (s > 0 ? "+ " : "- ");
                }
            }
        check("snap: the eye sits on the named side of each axis, target + distance kept", all, bad);
        const auto once = sp::snap(c, 0, 1);
        check("snap: looks_along says so", sp::looks_along(once, 0, 1) && !sp::looks_along(once, 0, -1), "");
        const auto twice = sp::snap(once, 0, 1);
        check("snap: a second click turns round", sp::looks_along(twice, 0, -1), num(twice.yaw));
        const auto top = sp::snap(c, 1, 1);
        check("snap: +Y keeps the yaw (the map stays the way round it was)", near(top.yaw, c.yaw), num(top.yaw));
    }

    // ── look + fly ──────────────────────────────────────────────────────────
    {
        m::Camera c;
        c.target = {0, 0, 0};
        c.distance = 5;
        const auto e0 = sp::eye(c);
        const auto r = sp::look(c, 0.4, 0);
        check("look: the eye stays where it is", same(sp::eye(r), e0, 1e-9), vec(sp::eye(r)));
        check("look: + turns the view right", sp::basis(r).forward.x > 0.3, num(sp::basis(r).forward.x));
        const auto u = sp::look(c, 0, 0.3);
        check("look: + tips the view up", sp::basis(u).forward.y > 0.2 && same(sp::eye(u), e0, 1e-9), num(sp::basis(u).forward.y));
        const auto cl = sp::look(c, 0, 5);
        check("look: pitch is clamped short of straight up", std::fabs(cl.pitch) <= sp::kMaxPitch + 1e-12, num(cl.pitch));

        const auto f = sp::fly(c, 2, 0, 0);
        check("fly: forward moves eye and target along the view", near(f.target.z, -2, 1e-9) && near(sp::eye(f).z, e0.z - 2, 1e-9), vec(f.target));
        const auto s = sp::fly(c, 0, 1, 1);
        check("fly: right and up follow the camera", near(s.target.x, 1, 1e-9) && near(s.target.y, 1, 1e-9), vec(s.target));
        check("fly: the view does not turn", near(f.yaw, c.yaw) && near(f.pitch, c.pitch) && near(f.distance, c.distance), "");
        check("fly_speed: grows with the map, within bounds",
              sp::fly_speed(1) == 1.5 && sp::fly_speed(20) > sp::fly_speed(10) && sp::fly_speed(1000) == 60, num(sp::fly_speed(20)));
    }

    // ── anchor distance ─────────────────────────────────────────────────────
    {
        check("anchor: a sensible distance is kept", near(sp::anchor_distance(4, 0.6), 4), num(sp::anchor_distance(4, 0.6)));
        check("anchor: from far away, brought in to 12 radii", near(sp::anchor_distance(80, 0.6), 7.2, 1e-9), num(sp::anchor_distance(80, 0.6)));
        check("anchor: too close, backed off to 3 radii", near(sp::anchor_distance(1, 2), 6), num(sp::anchor_distance(1, 2)));
        check("anchor: never under kMinDistance", sp::anchor_distance(0.1, 0.01) >= sp::kMinDistance, "");
    }

    // ── hop ─────────────────────────────────────────────────────────────────
    {
        const std::vector<sp::OnScreen> c = {
            {"me", 100, 100}, {"right", 200, 105}, {"far-right", 400, 100},
            {"up", 100, 20},  {"up-right", 160, 40}, {"diag", 180, 180},
        };
        check("hop: right -> the nearest that way", sp::hop(c, 100, 100, 1, 0, "me") == "right", sp::hop(c, 100, 100, 1, 0, "me"));
        check("hop: up (y down on screen) -> straight up beats up-right",
              sp::hop(c, 100, 100, 0, -1, "me") == "up", sp::hop(c, 100, 100, 0, -1, "me"));
        check("hop: left -> nothing that way", sp::hop(c, 100, 100, -1, 0, "me").empty(), sp::hop(c, 100, 100, -1, 0, "me"));
        check("hop: down -> inside the cone", sp::hop(c, 100, 100, 0, 1, "me") == "diag", sp::hop(c, 100, 100, 0, 1, "me"));
        check("hop: never itself", sp::hop({{"me", 100, 100}}, 100, 100, 1, 0, "me").empty(), "");
        check("hop: no direction -> nothing", sp::hop(c, 100, 100, 0, 0, "me").empty(), "");
        check("nearest: the one closest to the point", sp::nearest(c, 190, 110) == "right", sp::nearest(c, 190, 110));
        check("nearest: none on screen -> nothing", sp::nearest({}, 0, 0).empty(), "");
    }

    // ── find (jump) ─────────────────────────────────────────────────────────
    {
        Doc d;
        const auto red = vb::add_idea(d.j, d.map, {.title = "Red"});
        const auto infra = vb::add_idea(d.j, d.map, {.title = "Infrared"});
        const auto deep = vb::add_idea(d.j, d.map, {.title = "Deep red"});
        const auto redish = vb::add_idea(d.j, d.map, {.title = "Reddish"});
        const auto noted = vb::add_idea(d.j, d.map, {.title = "Blue"});
        vb::set_notes(d.j, d.map, noted, "Not red at all");
        vb::add_idea(d.j, d.map, {.title = "Green"});
        const auto r = sp::find(d.map, "RED");
        check("find: five match, case ignored", r.size() == 5, num(double(r.size())));
        check("find: exact title first", !r.empty() && r[0] == red, "");
        check("find: then a title that starts with it", r.size() > 1 && r[1] == redish, "");
        check("find: then a word start", r.size() > 2 && r[2] == deep, "");
        check("find: then inside a word", r.size() > 3 && r[3] == infra, "");
        check("find: notes last", r.size() > 4 && r[4] == noted, "");
        check("find: the limit holds", sp::find(d.map, "", 3).size() == 3, "");
        check("find: an empty query lists in creation order", sp::find(d.map, "", 8).front() == red, "");
        check("find: nothing matches -> empty", sp::find(d.map, "zebra").empty(), "");
    }

    // ── where you are ───────────────────────────────────────────────────────
    {
        Doc d;
        const auto core = vb::add_idea(d.j, d.map, {.title = "Core", .kind = m::Kind::Core});
        const auto box = vb::add_idea(d.j, d.map, {.title = "Box", .from = core, .kind = m::Kind::Container});
        vb::add_idea(d.j, d.map, {.title = "In", .container = box});
        d.map.set_focus(core);
        const auto s = sp::arrange(d.map, sp::Mode::Sphere, [](const m::Idea&) { return sp::Size{1.2, 0.5}; });
        const auto& b = s.blocks.at(box);
        const auto w_in = sp::where(d.map, s, b.at, b.at, box);
        check("where: at the container's centre you are inside it", w_in.inside == box && w_in.in_anchor, w_in.inside);
        const m::Vec3 out{b.at.x + b.radius() * 3, b.at.y, b.at.z};
        const auto w_out = sp::where(d.map, s, out, b.at, box);
        check("where: three radii out you are outside", w_out.inside.empty() && !w_out.in_anchor, w_out.inside);
        check("where: the distance from the anchor", near(w_out.distance, b.radius() * 3, 1e-9), num(w_out.distance));
        check("where: the side, in world axes", w_out.rel.x > 0 && near(w_out.rel.y, 0, 1e-9), vec(w_out.rel));
        check("signed1: one decimal, signed", sp::signed1(3.14) == "+3.1" && sp::signed1(-0.46) == "-0.5" && sp::signed1(0.01) == "0.0",
              sp::signed1(3.14) + " " + sp::signed1(-0.46));
    }
}
