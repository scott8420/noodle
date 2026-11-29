#include "model/SpaceWow.hpp"
#include "LayoutMath.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>

// SpaceWow.cpp -- the wow pass's numbers (index: model/SpaceWow.hpp).

namespace noodle::model::space {

namespace {
// Ease-out-back with a gentle constant: overshoots ~4.4 %, under kSettleOvershoot.
constexpr double kBack = 1.15;

std::uint64_t fnv(const std::string& s) {
    std::uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}
}  // namespace

double settle(double t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    const double u = t - 1;
    return 1 + (kBack + 1) * u * u * u + kBack * u * u;
}

Vec3 orbit_path(const Vec3& a, const Vec3& b, const Vec3& centre, double t) {
    if (t == 0) return a;
    if (t == 1) return b;
    const Vec3 ra = lm::sub(a, centre), rb = lm::sub(b, centre);
    const double la = lm::len(ra), lb = lm::len(rb);
    if (la < 1e-6 || lb < 1e-6) return lerp(a, b, t);
    const Vec3 ua = lm::mul(ra, 1 / la), ub = lm::mul(rb, 1 / lb);
    const double th = std::acos(std::clamp(lm::dot(ua, ub), -1.0, 1.0));
    if (th < 1e-4 || th > lm::kPi - 1e-3) return lerp(a, b, t);   // same way, or straight through
    const double s = std::sin(th);
    const Vec3 u = lm::add(lm::mul(ua, std::sin((1 - t) * th) / s), lm::mul(ub, std::sin(t * th) / s));
    return lm::add(centre, lm::mul(u, la + (lb - la) * t));
}

Uuid bloom_parent(const Map& m, const Scene& s, const Uuid& id) {
    Uuid best;
    int best_hop = INT_MAX;
    double best_w = -1;
    for (const auto& nb : m.neighbours(id)) {
        auto it = s.blocks.find(nb);
        if (it == s.blocks.end()) continue;
        const int hop = it->second.hop < 0 ? INT_MAX - 1 : it->second.hop;
        const auto* t = m.thread_between(id, nb);
        const double w = t ? t->weight : 0;
        if (hop < best_hop || (hop == best_hop && w > best_w) || (hop == best_hop && w == best_w && nb < best)) {
            best = nb;
            best_hop = hop;
            best_w = w;
        }
    }
    if (!best.empty()) return best;
    if (const auto* i = m.idea(id); i && !i->container.empty() && s.blocks.contains(i->container)) return i->container;
    return {};
}

double bloom_size(double t) { return std::max(0.0, settle(t)); }

Vec3 drift(const Uuid& id, double seconds, double amplitude) {
    const std::uint64_t h = fnv(id);
    auto unit = [h](int k) { return double((h >> (k * 10)) & 1023u) / 1023.0; };
    const double tau = 2 * lm::kPi;
    // Periods of 7..11 s, each axis its own: slow enough to read as floating.
    const double wx = tau / (7 + 4 * unit(0)), wy = tau / (7 + 4 * unit(1)), wz = tau / (7 + 4 * unit(2));
    const double px = tau * unit(3), py = tau * unit(4), pz = tau * unit(5);
    return {amplitude * 0.6 * std::sin(wx * seconds + px),
            amplitude * 0.6 * std::sin(wy * seconds + py),
            amplitude * 0.5 * std::sin(wz * seconds + pz)};
}

GlowLook thread_glow(Glow g) {
    switch (g) {
        case Glow::Dimmed: return {0.22, 1.0, 0.04};
        case Glow::Idle:   return {0.55, 1.0, 0.16};
        case Glow::Hover:  return {0.80, 1.3, 0.55};
        case Glow::Select: return {0.95, 1.6, 1.00};
    }
    return {0.55, 1.0, 0.16};
}

double pulse(double s, double seconds) {
    double phase = std::fmod(seconds / kPulsePeriod, 1.0);
    if (phase < 0) phase += 1;
    // The bead starts just before the selected end and leaves past the far
    // end, so it enters and exits instead of popping in the middle.
    const double c = -2 * kPulseWidth + phase * (1 + 4 * kPulseWidth);
    const double d = (s - c) / kPulseWidth;
    return std::exp(-d * d);
}

double dof_blur(double depth, double focus_depth) {
    if (focus_depth <= 0) return 0;
    const double d = depth - focus_depth;
    const double off = std::fabs(d) - kDofBand * focus_depth;
    if (off <= 0) return 0;
    const double reach = focus_depth * (d < 0 ? 0.6 : 1.0);   // the near side softens sooner
    return kDofMax * ramp(0, 1, off / reach);
}

}  // namespace noodle::model::space
