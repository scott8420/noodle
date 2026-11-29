#include "model/Layout.hpp"
#include "LayoutMath.hpp"

#include <algorithm>
#include <cmath>

// Layout_tidy.cpp -- overlap relaxation (index: Layout.hpp).
//
// A force pass that keeps rough positions (ARCHITECTURE "Canvas ... an
// overlap-removal Tidy"):
//   * every overlapping pair is pushed apart along its SHALLOWER axis (Plane,
//     Rings: boxes) or along the line between centres (Sphere: balls);
//   * a pinned (fixed) item never moves -- the other one takes the whole push;
//   * for the first two thirds of the budget, free items are pulled 10% back
//     toward their targets, so the result stays near the shells; the last
//     third only separates, so it ends as clean as it can;
//   * Sphere / Rings items are put back on their shell after every pass
//     (angular repulsion on the shell);
//   * pairs are visited in a fixed order and nothing is random: same input,
//     same output.

namespace noodle::model {

namespace {

struct Hit { bool yes = false; Vec3 push; };

Hit collide(const Layout::Item& a, const Layout::Item& b, Layout::Mode mode, double gap, std::size_t j) {
    Hit h;
    if (mode == Layout::Mode::Sphere) {
        const double need = std::max(a.size.w, a.size.h) / 2 + std::max(b.size.w, b.size.h) / 2 + gap;
        Vec3 d = lm::sub(b.at, a.at);
        const double dist = lm::len(d);
        if (dist >= need) return h;
        // Exactly on top of each other: a fixed, index-derived way out.
        d = dist > 1e-9 ? lm::mul(d, 1.0 / dist)
                        : lm::unit({std::cos(2.4 * static_cast<double>(j)), std::sin(2.4 * static_cast<double>(j)), 0.3});
        h.yes = true;
        h.push = lm::mul(d, need - dist);
        return h;
    }
    if (mode == Layout::Mode::Rings && std::fabs(a.at.z - b.at.z) > 1e-6) return h;   // different rings
    const double dx = b.at.x - a.at.x, dy = b.at.y - a.at.y;
    const double px = (a.size.w + b.size.w) / 2 + gap - std::fabs(dx);
    const double py = (a.size.h + b.size.h) / 2 + gap - std::fabs(dy);
    if (px <= 0 || py <= 0) return h;
    h.yes = true;
    if (px < py) h.push = {dx < 0 ? -px : px, 0, 0};
    else         h.push = {0, dy < 0 ? -py : py, 0};
    return h;
}

void to_shell(Layout::Item& it, Layout::Mode mode) {
    if (it.fixed || it.shell <= 0) return;
    if (mode == Layout::Mode::Sphere) {
        it.at = lm::mul(lm::unit(it.at, lm::unit(it.target)), it.shell);
    } else if (mode == Layout::Mode::Rings) {
        const Vec3 xy = lm::unit({it.at.x, it.at.y, 0}, lm::unit({it.target.x, it.target.y, 0}));
        it.at = {xy.x * it.shell, xy.y * it.shell, it.at.z};
    }
}

}  // namespace

int Layout::relax(std::vector<Item>& items, Mode mode, double gap, int iterations) {
    const std::size_t n = items.size();
    const int pull_until = iterations * 2 / 3;
    for (int pass = 0; pass < iterations; ++pass) {
        bool any = false;
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t j = i + 1; j < n; ++j) {
                Item& a = items[i];
                Item& b = items[j];
                if (a.fixed && b.fixed) continue;
                const Hit h = collide(a, b, mode, gap, j);
                if (!h.yes) continue;
                any = true;
                if (a.fixed)      b.at = lm::add(b.at, h.push);
                else if (b.fixed) a.at = lm::sub(a.at, h.push);
                else {
                    a.at = lm::sub(a.at, lm::mul(h.push, 0.5));
                    b.at = lm::add(b.at, lm::mul(h.push, 0.5));
                }
            }
        }
        if (pass < pull_until)
            for (auto& it : items)
                if (!it.fixed) it.at = lm::add(it.at, lm::mul(lm::sub(it.target, it.at), 0.1));
        for (auto& it : items) to_shell(it, mode);
        if (!any && pass >= pull_until) break;
    }
    // What is left (half the gap of slack: "touching" is not overlapping).
    int left = 0;
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = i + 1; j < n; ++j)
            if (collide(items[i], items[j], mode, gap * 0.5, j).yes) ++left;
    return left;
}

}  // namespace noodle::model
