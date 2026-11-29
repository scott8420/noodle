#include "model/SpaceGeom.hpp"
#include "LayoutMath.hpp"

#include <algorithm>
#include <cmath>

// SpaceGeom.cpp -- see the header (index: include/model/SpaceGeom.hpp).

namespace noodle::model::space {

const ViewId& view_of(Mode m) { return m == Mode::Rings ? views::kRings : views::kSphere; }

Layout::Options layout_options(Mode m, const SizeFn& size) {
    Layout::Options o;
    o.mode = m == Mode::Rings ? Layout::Mode::Rings : Layout::Mode::Sphere;
    o.view = view_of(m);
    if (size) o.extent = [size](const Idea& i) { const Size s = size(i); return Layout::Extent{s.w, s.h}; };
    o.dr = 3.0;
    o.dz = 2.5;
    o.gap = 0.35;
    o.pad = 0.5;
    o.empty = {2.4, 2.4};
    o.iterations = 120;
    return o;
}

Scene arrange(const Map& m, Mode mode, const SizeFn& size) {
    Scene s;
    const auto r = Layout::run(m, layout_options(mode, size));
    if (auto f = r.focus_of.find(""); f != r.focus_of.end()) s.focus = f->second;
    for (const Idea* i : m.ideas()) {
        auto it = r.ideas.find(i->id);
        if (it == r.ideas.end()) continue;
        const auto& p = it->second;
        Block b;
        b.at = p.at;
        if (mode == Mode::Rings) b.at.z = -b.at.z;   // rings recede from the camera
        b.w = p.size.w;
        b.h = p.size.h;
        b.hop = p.hop;
        b.container = i->kind == Kind::Container;
        b.scope = p.scope;
        s.radius = std::max(s.radius, lm::len(b.at) + b.radius());
        s.blocks[i->id] = b;
        s.order.push_back(i->id);
    }
    for (const Thread* t : m.threads()) {
        auto a = s.blocks.find(t->a), b = s.blocks.find(t->b);
        if (a == s.blocks.end() || b == s.blocks.end()) continue;
        if (m.within(t->a, t->b) || m.within(t->b, t->a)) continue;   // a container to its own member
        Ribbon rb;
        rb.id = t->id;
        rb.a = t->a;
        rb.b = t->b;
        rb.pa = a->second.at;
        rb.pb = b->second.at;
        rb.pc = lift(rb.pa, rb.pb);
        rb.weight = t->weight;
        s.ribbons.push_back(rb);
    }
    return s;
}

Vec3 lift(const Vec3& a, const Vec3& b) {
    const Vec3 mid = lm::mul(lm::add(a, b), 0.5);
    const Vec3 ab = lm::sub(b, a);
    const double len = lm::len(ab);
    Vec3 out;
    if (lm::len(mid) > 1e-6 * std::max(1.0, len)) out = lm::unit(mid);
    else out = lm::unit(lm::cross(ab, {0, 1, 0}), {0, 1, 0});   // through the origin: bow sideways
    return lm::add(mid, lm::mul(out, 0.22 * len));
}

Vec3 on_curve(const Vec3& a, const Vec3& c, const Vec3& b, double t) {
    const double u = 1 - t;
    return lm::add(lm::add(lm::mul(a, u * u), lm::mul(c, 2 * u * t)), lm::mul(b, t * t));
}

Vec3 eye(const Camera& c) {
    const Vec3 d{std::cos(c.pitch) * std::sin(c.yaw), std::sin(c.pitch), std::cos(c.pitch) * std::cos(c.yaw)};
    return lm::add(c.target, lm::mul(d, c.distance));
}

Basis basis(const Camera& c) {
    Basis b;
    b.forward = lm::unit(lm::sub(c.target, eye(c)), {0, 0, -1});
    b.right = lm::unit(lm::cross(b.forward, {0, 1, 0}), {1, 0, 0});
    b.up = lm::cross(b.right, b.forward);
    return b;
}

double fit_distance(double radius, double fov_y, double aspect) {
    const double fy = fov_y / 2;
    const double fx = std::atan(std::tan(fy) * std::max(aspect, 0.05));
    const double d = std::max(radius, 0.5) / std::sin(std::min(fy, fx)) * 1.08;
    return std::clamp(d, kMinDistance, kMaxDistance);
}

double yaw_away(const Vec3& away) {
    // eye(c) sits at target + (sin yaw, ., cos yaw) * distance: the far side
    // of the centre from `away` is the direction -away in the xz plane.
    if (std::hypot(away.x, away.z) < 1e-9) return 0;
    return std::atan2(-away.x, -away.z);
}

double swing_yaw(const Vec3& away, double current) {
    if (away.x * std::sin(current) + away.z * std::cos(current) <= 0) return current;   // already behind
    const double base = yaw_away(away);
    const double a = base + kSwingAside, b = base - kSwingAside;
    return std::fabs(std::remainder(a - current, 2 * M_PI)) <= std::fabs(std::remainder(b - current, 2 * M_PI)) ? a : b;
}

Uuid pick(const Scene& s, const Vec3& o, const Vec3& dir, const Basis& b, const PickableFn& can) {
    Uuid best;
    double best_t = 1e300;
    const double facing = lm::dot(dir, b.forward);
    if (std::fabs(facing) > 1e-9)
        for (const auto& [id, k] : s.blocks) {
            if (k.container || (can && !can(id))) continue;
            const double t = lm::dot(lm::sub(k.at, o), b.forward) / facing;
            if (t <= 0 || t >= best_t) continue;
            const Vec3 local = lm::sub(lm::add(o, lm::mul(dir, t)), k.at);
            if (std::fabs(lm::dot(local, b.right)) <= k.w / 2 && std::fabs(lm::dot(local, b.up)) <= k.h / 2) {
                best = id;
                best_t = t;
            }
        }
    if (!best.empty()) return best;
    double best_r = 1e300;   // containers: the innermost sphere the ray passes through
    for (const auto& [id, k] : s.blocks) {
        if (!k.container || (can && !can(id))) continue;
        const Vec3 oc = lm::sub(o, k.at);
        const double bq = lm::dot(oc, dir), cq = lm::dot(oc, oc) - k.radius() * k.radius();
        const double disc = bq * bq - cq;
        if (disc < 0 || -bq + std::sqrt(disc) <= 0) continue;
        if (k.radius() < best_r) { best = id; best_r = k.radius(); }
    }
    return best;
}

std::vector<Uuid> path(const Map& m, const Uuid& scope) {
    std::vector<Uuid> out;
    const Idea* i = m.idea(scope);
    if (!i || i->kind != Kind::Container) return out;
    for (std::size_t guard = 0; i && guard <= m.idea_count(); ++guard) {
        out.push_back(i->id);
        i = i->container.empty() ? nullptr : m.idea(i->container);
    }
    std::reverse(out.begin(), out.end());
    return out;
}

bool inside(const Map& m, const Uuid& id, const Uuid& scope) {
    if (scope.empty()) return true;
    return id != scope && m.within(id, scope);
}

Frame frame(const Map& m, const Scene& s, const Uuid& scope) {
    Frame f;
    auto c = s.blocks.find(scope);
    if (scope.empty() || c == s.blocks.end()) {
        f.radius = s.radius;
        return f;
    }
    f.centre = c->second.at;
    f.radius = c->second.radius();
    for (const auto& [id, b] : s.blocks)
        if (inside(m, id, scope)) f.radius = std::max(f.radius, lm::len(lm::sub(b.at, f.centre)) + b.radius());
    return f;
}

bool leaves(double distance, double fitted) { return distance > fitted * kLeaveFactor; }

double screen_px(double world, double depth, double fov_y, double viewport_h) {
    if (depth <= 1e-6) return 1e9;   // at or behind the eye: as big as it gets
    return world / (2 * depth * std::tan(fov_y / 2)) * viewport_h;
}

double ramp(double lo, double hi, double x) {
    if (hi <= lo) return x >= hi ? 1 : 0;
    const double t = std::clamp((x - lo) / (hi - lo), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

Lod block_lod(double px) {
    Lod l;
    l.face = ramp(kDotPx[0], kDotPx[1], px);
    l.dot = 1 - l.face;
    l.notes = ramp(kNotesPx[0], kNotesPx[1], px);
    return l;
}

double members_shown(double px) { return ramp(kMembersPx[0], kMembersPx[1], px); }

double fade(int hop) {
    if (hop < 0) return 0.32;
    return std::max(0.45, 1.0 - 0.13 * hop);
}

double ease(double t) {
    t = std::clamp(t, 0.0, 1.0);
    const double u = 1 - t;
    return 1 - u * u * u;
}

Vec3 lerp(const Vec3& a, const Vec3& b, double t) { return lm::add(a, lm::mul(lm::sub(b, a), t)); }

}  // namespace noodle::model::space
