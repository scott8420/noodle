#include "model/SpaceTour.hpp"
#include "LayoutMath.hpp"
#include "model/Outline.hpp"

#include <algorithm>
#include <cmath>

// SpaceTour.cpp -- the fly-through's path (see the header).

namespace noodle::model::space {

namespace {

Vec3 lerp(const Vec3& a, const Vec3& b, double t) { return lm::add(a, lm::mul(lm::sub(b, a), t)); }

// The shortest way round from a to b.
double turn(double a, double b) { return std::remainder(b - a, 2 * lm::kPi); }

Camera blend(const Camera& a, const Camera& b, double u) {
    Camera c;
    c.target = lerp(a.target, b.target, u);
    c.yaw = a.yaw + turn(a.yaw, b.yaw) * u;
    c.pitch = a.pitch + (b.pitch - a.pitch) * u;
    // Distance in log space: a zoom that feels even all the way.
    const double da = std::max(a.distance, 1e-3), db = std::max(b.distance, 1e-3);
    c.distance = da * std::pow(db / da, u);
    return c;
}

}  // namespace

double smooth(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * t * (t * (t * 6 - 15) + 10);
}

Camera Tour::at(double t) const {
    if (legs.empty()) return {};
    t = std::clamp(t, 0.0, seconds);
    const auto it = std::find_if(legs.begin(), legs.end(), [&](const Leg& l) { return t < l.start + l.seconds; });
    const Leg& l = it == legs.end() ? legs.back() : *it;
    const double u = l.seconds > 0 ? std::clamp((t - l.start) / l.seconds, 0.0, 1.0) : 1.0;
    switch (l.kind) {
        case Leg::Kind::Hold: {
            // A steady slow turn: constant speed, so holds join moves smoothly
            // enough at 30 frames a second, and nothing stops dead.
            Camera c = l.from;
            c.yaw = l.from.yaw + (l.to.yaw - l.from.yaw) * u;
            return c;
        }
        case Leg::Kind::Move: {
            const double e = smooth(u);
            Camera c = blend(l.from, l.to, e);
            c.distance *= 1 + kTourLift * std::sin(lm::kPi * e);
            return c;
        }
        case Leg::Kind::Orbit: {
            Camera c = l.from;
            c.yaw = l.from.yaw + (l.to.yaw - l.from.yaw) * smooth(u);
            return c;
        }
    }
    return l.from;
}

int Tour::frames(int fps) const { return std::max(1, int(std::ceil(seconds * std::max(fps, 1) - 1e-9))); }

Camera stop_camera(const Block& b, const Vec3& centre, const Camera& from, const TourOptions& o) {
    // The eye's direction from the target: away from the centre, lifted a
    // little so the stop is seen slightly from above.
    Vec3 dir = lm::sub(b.at, centre);
    if (lm::len(dir) < 1e-6) dir = lm::sub(eye(from), from.target);
    dir = lm::unit(dir, {0, 0, 1});
    dir = lm::unit(lm::add(dir, {0, 0.25, 0}), {0, 0, 1});
    Camera c;
    c.target = b.at;
    c.yaw = std::atan2(dir.x, dir.z);
    c.pitch = std::clamp(std::asin(std::clamp(dir.y, -1.0, 1.0)), -kMaxPitch, kMaxPitch);
    // Room for the block and a ring of neighbours round it.
    const double r = std::max(b.radius() * (b.container ? 1.3 : 3.2), 1.4);
    c.distance = fit_distance(r, o.fov_y, o.aspect);
    return c;
}

std::vector<Uuid> tour_stops(const Map& m, const Scene& s, Mode mode, int max_stops) {
    if (max_stops <= 0 || s.blocks.empty()) return {};
    const outline::Tree t = outline::build(m, view_of(mode));
    std::vector<Uuid> cand;
    for (const Uuid& id : t.order()) {
        const Idea* i = m.idea(id);
        if (!i || !s.blocks.contains(id)) continue;
        if (auto r = t.reached.find(id); r != t.reached.end() && !r->second) continue;
        if (i->kind == Kind::Embellishment && id != t.focus) continue;
        cand.push_back(id);
    }
    // Nearest first (the outline's depth), the outline's order within a depth;
    // the focus leads.
    std::stable_sort(cand.begin(), cand.end(), [&](const Uuid& a, const Uuid& b) {
        if ((a == t.focus) != (b == t.focus)) return a == t.focus;
        return t.depth(a) < t.depth(b);
    });
    if (int(cand.size()) > max_stops) cand.resize(std::size_t(max_stops));
    return cand;
}

Tour tour(const Map& m, const Scene& s, Mode mode, const Camera& overview, const TourOptions& o) {
    Tour tr;
    double at = 0;
    const auto add = [&](Leg::Kind k, double secs, const Camera& from, const Camera& to) {
        Leg l;
        l.kind = k;
        l.start = at;
        l.seconds = secs;
        l.from = from;
        l.to = to;
        tr.legs.push_back(l);
        at += secs;
        return to;
    };
    Camera here = overview;
    here.pitch = std::clamp(here.pitch, -kMaxPitch, kMaxPitch);
    const Camera start = here;
    add(Leg::Kind::Hold, kTourIntro, here, here);

    tr.stops = tour_stops(m, s, mode, o.max_stops);
    if (tr.stops.size() < 2) {
        // Nothing to go between: one slow full turn round the whole.
        Camera to = here;
        to.yaw += 2 * lm::kPi;
        add(Leg::Kind::Orbit, kTourAlone, here, to);
        tr.seconds = at;
        return tr;
    }
    for (const Uuid& id : tr.stops) {
        Camera c = stop_camera(s.blocks.at(id), overview.target, here, o);
        // Arrive from the side we are already on, not the long way round.
        c.yaw = here.yaw + turn(here.yaw, c.yaw);
        here = add(Leg::Kind::Move, kTourMove, here, c);
        Camera spun = here;
        spun.yaw += kTourSpin;
        here = add(Leg::Kind::Hold, kTourHold, here, spun);
    }
    Camera back = start;
    back.yaw = here.yaw + turn(here.yaw, start.yaw);
    here = add(Leg::Kind::Move, kTourReturn, here, back);
    Camera round = here;
    round.yaw += lm::kPi;
    add(Leg::Kind::Orbit, kTourOrbit, here, round);
    tr.seconds = at;
    return tr;
}

}  // namespace noodle::model::space
