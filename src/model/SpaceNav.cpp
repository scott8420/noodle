#include "model/SpaceNav.hpp"
#include "LayoutMath.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

// SpaceNav.cpp -- see the header (index: include/model/SpaceNav.hpp).

namespace noodle::model::space {

namespace {
const Vec3 kAxes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};

// The direction from the target to the eye (what eye() scales by distance).
Vec3 out_dir(const Camera& c) {
    return {std::cos(c.pitch) * std::sin(c.yaw), std::sin(c.pitch), std::cos(c.pitch) * std::cos(c.yaw)};
}

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& ch : o) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return o;
}
}  // namespace

// ── the axis gizmo ──────────────────────────────────────────────────────────

std::vector<GizmoEnd> gizmo(const Basis& b) {
    std::vector<GizmoEnd> ends;
    for (int a = 0; a < 3; ++a)
        for (int s : {1, -1}) {
            const Vec3 v = lm::mul(kAxes[a], s);
            ends.push_back({a, s, lm::dot(v, b.right), lm::dot(v, b.up), -lm::dot(v, b.forward)});
        }
    std::stable_sort(ends.begin(), ends.end(), [](const GizmoEnd& p, const GizmoEnd& q) { return p.depth < q.depth; });
    return ends;
}

int gizmo_hit(const std::vector<GizmoEnd>& ends, double x, double y, double r) {
    for (int k = int(ends.size()) - 1; k >= 0; --k)
        if (std::hypot(ends[k].x - x, ends[k].y - y) <= r) return k;
    return -1;
}

bool looks_along(const Camera& c, int axis, int sign) {
    const Vec3 d = out_dir(c);
    return lm::dot(d, lm::mul(kAxes[axis], sign)) > 0.985;
}

Camera snap(const Camera& c, int axis, int sign) {
    if (looks_along(c, axis, sign)) sign = -sign;   // already there: turn round
    Camera o = c;
    switch (axis) {
        case 0: o.pitch = 0; o.yaw = sign > 0 ? lm::kPi / 2 : -lm::kPi / 2; break;
        case 1: o.pitch = sign * kMaxPitch; break;   // keep the yaw: the map stays the way round it was
        default: o.pitch = 0; o.yaw = sign > 0 ? 0 : lm::kPi; break;
    }
    return o;
}

// ── look and fly ────────────────────────────────────────────────────────────

Camera look(const Camera& c, double dyaw, double dpitch) {
    const Vec3 e = eye(c);
    Camera o = c;
    // The eye sits at target + out * distance; looking the other way round
    // the eye is turning out the opposite way, so the angles flip sign.
    o.yaw = std::remainder(c.yaw - dyaw, 2 * lm::kPi);
    o.pitch = std::clamp(c.pitch - dpitch, -kMaxPitch, kMaxPitch);
    o.target = lm::sub(e, lm::mul(out_dir(o), o.distance));
    return o;
}

Camera fly(const Camera& c, double forward, double right, double up) {
    const Basis b = basis(c);
    Camera o = c;
    const Vec3 d = lm::add(lm::add(lm::mul(b.forward, forward), lm::mul(b.right, right)), lm::mul(b.up, up));
    o.target = lm::add(c.target, d);
    return o;
}

double fly_speed(double scene_radius) { return std::clamp(scene_radius * 0.45, 1.5, 60.0); }

// ── anchor ──────────────────────────────────────────────────────────────────

double anchor_distance(double current, double radius) {
    const double r = std::max(radius, 0.3);
    return std::clamp(std::clamp(current, 3 * r, 12 * r), kMinDistance, kMaxDistance);
}

// ── hop ─────────────────────────────────────────────────────────────────────

Uuid hop(const std::vector<OnScreen>& c, double x0, double y0, double dx, double dy, const Uuid& from) {
    const double l = std::hypot(dx, dy);
    if (l < 1e-9) return {};
    dx /= l;
    dy /= l;
    const double cone = std::tan(kHopCone * lm::kPi / 180);
    Uuid best;
    double best_score = 1e300;
    for (const auto& o : c) {
        if (o.id == from) continue;
        const double vx = o.x - x0, vy = o.y - y0;
        const double along = vx * dx + vy * dy;
        const double side = std::fabs(vx * dy - vy * dx);
        if (along <= 0.5 || side > along * cone) continue;
        const double score = along + 2 * side;
        if (score < best_score) { best_score = score; best = o.id; }
    }
    return best;
}

Uuid nearest(const std::vector<OnScreen>& c, double x0, double y0) {
    Uuid best;
    double bd = 1e300;
    for (const auto& o : c)
        if (const double d = std::hypot(o.x - x0, o.y - y0); d < bd) { bd = d; best = o.id; }
    return best;
}

// ── jump ────────────────────────────────────────────────────────────────────

std::vector<Uuid> find(const Map& m, std::string_view query, std::size_t limit) {
    const std::string q = lower(query);
    std::vector<std::pair<int, const Idea*>> hits;
    for (const Idea* i : m.ideas()) {
        if (q.empty()) { hits.push_back({0, i}); continue; }
        const std::string t = lower(i->title.empty() ? "untitled" : i->title);
        int rank = -1;
        if (t == q) rank = 0;
        else if (t.rfind(q, 0) == 0) rank = 1;
        else if (auto p = t.find(q); p != std::string::npos) {
            rank = 3;
            for (; p != std::string::npos; p = t.find(q, p + 1))
                if (!std::isalnum(static_cast<unsigned char>(t[p - 1]))) { rank = 2; break; }
        } else if (lower(i->notes).find(q) != std::string::npos) rank = 4;
        if (rank >= 0) hits.push_back({rank, i});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<Uuid> out;
    for (const auto& [r, i] : hits) {
        if (out.size() >= limit) break;
        out.push_back(i->id);
    }
    return out;
}

// ── where you are ───────────────────────────────────────────────────────────

Where where(const Map& m, const Scene& s, const Vec3& eye_at, const Vec3& anchor_at, const Uuid& anchor) {
    Where w;
    w.rel = lm::sub(eye_at, anchor_at);
    w.distance = lm::len(w.rel);
    double best = 1e300;
    for (const auto& [id, b] : s.blocks) {
        if (!b.container) continue;
        const double d = lm::len(lm::sub(eye_at, b.at));
        if (d < b.radius() && b.radius() < best) { best = b.radius(); w.inside = id; }
        if (id == anchor && d < b.radius()) w.in_anchor = true;
    }
    (void)m;
    return w;
}

std::string signed1(double v) {
    char buf[32];
    if (std::fabs(v) < 0.05) return "0.0";
    std::snprintf(buf, sizeof buf, "%+.1f", v);
    return buf;
}

}  // namespace noodle::model::space
