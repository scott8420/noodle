#include "model/Layout.hpp"
#include "LayoutMath.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <set>

// Layout_shells.cpp -- directions and mixes (index: Layout.hpp).
//
//   shell 1   the focus's neighbours, evenly spread (a circle in Plane / Rings,
//             Fibonacci points in Sphere), in creation order, the whole set
//             turned so the HEAVIEST thread sits at the front. Changing a
//             weight turns the ring; it never reshuffles it.
//   deeper    an idea aims at the weight-normalised mix of its parents'
//             directions (R4.4: a mix sits at the weighted midpoint);
//             siblings with the same parents fan out around that aim.
//   radius    shell h sits at least dr (and a block's size) beyond h-1, and
//             far enough out that its ring has room for its blocks.

namespace noodle::model {

namespace {
constexpr Vec3 kFront2{1, 0, 0};   // Plane / Rings: "front" is to the right
constexpr Vec3 kFront3{0, 0, 1};   // Sphere: toward the default camera
}  // namespace

std::vector<Vec3> Layout::fibonacci(int n) {
    std::vector<Vec3> out;
    if (n <= 0) return out;
    if (n == 1) return {kFront3};
    const double golden = lm::kPi * (3.0 - std::sqrt(5.0));
    for (int k = 0; k < n; ++k) {
        const double z = 1.0 - 2.0 * (k + 0.5) / n;   // top to bottom, never the exact poles
        const double r = std::sqrt(std::max(0.0, 1.0 - z * z));
        const double t = golden * k;
        out.push_back({r * std::cos(t), r * std::sin(t), z});
    }
    return out;
}

Vec3 Layout::mix(const std::vector<std::pair<Vec3, double>>& dirs) {
    if (dirs.empty()) return kFront2;
    Vec3 sum;
    double total = 0;
    for (const auto& [d, w] : dirs) { sum = lm::add(sum, lm::mul(d, w)); total += w; }
    if (total > 0) sum = lm::mul(sum, 1.0 / total);
    // Parents straight across from each other cancel out: aim square to the
    // heaviest one instead (the first given -- callers sort heaviest first).
    if (lm::len(sum) < 1e-6) {
        const Vec3& h = dirs.front().first;
        return std::fabs(h.z) < 1e-9 ? Vec3{-h.y, h.x, 0} : lm::perp(h);
    }
    return lm::unit(sum);
}

void Layout::shells(const Ctx& c, Scope& s) {
    s.local.clear();
    s.hop.clear();
    s.shell.clear();
    s.overlaps = 0;
    s.focus.clear();
    s.lo = s.hi = {};
    if (s.nodes.empty()) return;

    // Connected clusters, each in creation order, clusters by their first member.
    std::map<Uuid, int> idx;
    for (std::size_t k = 0; k < s.nodes.size(); ++k) idx[s.nodes[k]] = static_cast<int>(k);
    std::set<Uuid> seen;
    std::vector<std::vector<Uuid>> comps;
    for (const Uuid& n : s.nodes) {
        if (seen.contains(n)) continue;
        std::vector<Uuid> comp;
        std::deque<Uuid> q{n};
        seen.insert(n);
        while (!q.empty()) {
            const Uuid at = q.front();
            q.pop_front();
            comp.push_back(at);
            if (auto it = s.adj.find(at); it != s.adj.end())
                for (const auto& [x, w] : it->second) if (seen.insert(x).second) q.push_back(x);
        }
        std::sort(comp.begin(), comp.end(), [&](const Uuid& a, const Uuid& b) { return idx[a] < idx[b]; });
        comps.push_back(std::move(comp));
    }

    s.focus = pick_focus(c, s, s.nodes);
    if (c.o.mode == Mode::Plane) {
        // A writer's canvas has several islands: each is its own small world
        // around its own focus, and the islands sit side by side.
        for (const auto& comp : comps) {
            const bool mine = std::find(comp.begin(), comp.end(), s.focus) != comp.end();
            shell_component(c, s, comp, mine ? s.focus : pick_focus(c, s, comp));
        }
        pack_components(c, s, comps);
    } else {
        // One world around one focus; everything it cannot reach goes far back (R4.6).
        std::vector<Uuid> lost;
        for (const auto& comp : comps) {
            if (std::find(comp.begin(), comp.end(), s.focus) != comp.end()) shell_component(c, s, comp, s.focus);
            else lost.insert(lost.end(), comp.begin(), comp.end());
        }
        std::sort(lost.begin(), lost.end(), [&](const Uuid& a, const Uuid& b) { return idx[a] < idx[b]; });
        unreached_shell(c, s, lost);
    }

    // Content bounds, blocks included.
    bool first = true;
    for (const Uuid& n : s.nodes) {
        const Vec3& p = s.local.at(n);
        const Extent& e = s.size.at(n);
        const double rz = c.o.mode == Mode::Sphere ? std::max(e.w, e.h) / 2 : 0;
        const Vec3 lo{p.x - e.w / 2, p.y - e.h / 2, p.z - rz}, hi{p.x + e.w / 2, p.y + e.h / 2, p.z + rz};
        if (first) { s.lo = lo; s.hi = hi; first = false; continue; }
        s.lo = {std::min(s.lo.x, lo.x), std::min(s.lo.y, lo.y), std::min(s.lo.z, lo.z)};
        s.hi = {std::max(s.hi.x, hi.x), std::max(s.hi.y, hi.y), std::max(s.hi.z, hi.z)};
    }
}

void Layout::shell_component(const Ctx& c, Scope& s, const std::vector<Uuid>& comp, const Uuid& focus) {
    const auto hop = hops(s, focus);
    const bool flat = c.o.mode != Mode::Sphere;
    std::map<Uuid, int> idx;
    for (std::size_t k = 0; k < comp.size(); ++k) idx[comp[k]] = static_cast<int>(k);

    int deepest = 0;
    for (const Uuid& n : comp) deepest = std::max(deepest, hop.at(n));
    std::vector<std::vector<Uuid>> ring(deepest + 1);
    for (const Uuid& n : comp) ring[hop.at(n)].push_back(n);   // creation order within a shell

    const auto weight = [&](const Uuid& a, const Uuid& b) {
        auto it = s.adj.find(a);
        if (it == s.adj.end()) return 0.0;
        auto jt = it->second.find(b);
        return jt == it->second.end() ? 0.0 : jt->second;
    };
    const auto big = [&](const Uuid& n) { const auto& e = s.size.at(n); return std::max(e.w, e.h); };
    const auto along = [&](const Uuid& n) { const auto& e = s.size.at(n); return (e.w + e.h) / 2 + c.o.gap; };

    // Radii.
    std::vector<double> rad(deepest + 1, 0.0);
    for (int h = 1; h <= deepest; ++h) {
        double prev = 0, cur = 0, room = 0;
        for (const Uuid& n : ring[h - 1]) prev = std::max(prev, big(n));
        for (const Uuid& n : ring[h]) {
            cur = std::max(cur, big(n));
            room += flat ? along(n) : along(n) * along(n);
        }
        const double step = std::max(c.o.dr, (prev + cur) / 2 + c.o.gap);
        const double need = flat ? room / (2 * lm::kPi) : 1.15 * std::sqrt(room / (4 * lm::kPi));
        rad[h] = std::max(rad[h - 1] + step, need);
    }

    // Shell 1: even, creation order, turned so the heaviest is at the front.
    std::map<Uuid, Vec3> dir;
    dir[focus] = {};
    if (deepest >= 1) {
        const auto& r1 = ring[1];
        const int n = static_cast<int>(r1.size());
        std::size_t heavy = 0;
        for (std::size_t k = 1; k < r1.size(); ++k)
            if (weight(r1[k], focus) > weight(r1[heavy], focus)) heavy = k;
        std::vector<Vec3> d;
        if (flat) {
            for (int k = 0; k < n; ++k) {
                const double t = 2 * lm::kPi * (k - static_cast<int>(heavy)) / n;
                d.push_back({std::cos(t), std::sin(t), 0});
            }
        } else {
            d = fibonacci(n);
            const Vec3 from = d[heavy];
            const Vec3 axis = lm::cross(from, kFront3);
            const double angle = std::acos(std::clamp(lm::dot(from, kFront3), -1.0, 1.0));
            if (lm::len(axis) > 1e-9) {
                const Vec3 k = lm::unit(axis);
                for (auto& v : d) v = lm::unit(lm::rotate(v, k, angle));
            } else if (lm::dot(from, kFront3) < 0) {
                for (auto& v : d) v = {-v.x, v.y, -v.z};   // half a turn about y
            }
        }
        for (int k = 0; k < n; ++k) dir[r1[k]] = d[k];
    }

    // Deeper shells: the weighted mix of the parents, siblings fanned.
    for (int h = 2; h <= deepest; ++h) {
        std::vector<std::string> keys;                 // first-seen order of parent sets
        std::map<std::string, std::vector<Uuid>> group;
        std::map<Uuid, Vec3> aim;
        for (const Uuid& n : ring[h]) {
            std::vector<std::pair<Uuid, double>> up;
            if (auto it = s.adj.find(n); it != s.adj.end())
                for (const auto& [p, w] : it->second)
                    if (hop.at(p) == h - 1) up.push_back({p, w});
            std::stable_sort(up.begin(), up.end(), [&](const auto& a, const auto& b) {
                return a.second != b.second ? a.second > b.second : idx[a.first] < idx[b.first];
            });
            std::vector<std::pair<Vec3, double>> d;
            std::vector<Uuid> ids;
            for (const auto& [p, w] : up) { d.push_back({dir.at(p), w}); ids.push_back(p); }
            aim[n] = mix(d);
            std::sort(ids.begin(), ids.end());
            std::string key;
            for (const auto& p : ids) key += p + ",";
            if (!group.contains(key)) keys.push_back(key);
            group[key].push_back(n);
        }
        for (const auto& key : keys) {
            const auto& g = group[key];
            const int k = static_cast<int>(g.size());
            double sep = 0;
            for (const Uuid& n : g) sep += along(n);
            sep /= k;
            for (int i = 0; i < k; ++i) {
                const Vec3 a = aim[g[i]];
                if (k == 1) { dir[g[i]] = a; continue; }
                if (flat) {
                    const double base = std::atan2(a.y, a.x);
                    const double t = base + (i - (k - 1) / 2.0) * sep / rad[h];
                    dir[g[i]] = {std::cos(t), std::sin(t), 0};
                } else {
                    const double cone = std::min(lm::kPi / 3, std::max(sep / (2 * rad[h]), k * sep / (2 * lm::kPi * rad[h])));
                    const Vec3 u = lm::perp(a), v = lm::cross(a, u);
                    const double phi = 2 * lm::kPi * i / k;
                    const Vec3 side = lm::add(lm::mul(u, std::cos(phi)), lm::mul(v, std::sin(phi)));
                    dir[g[i]] = lm::unit(lm::add(lm::mul(a, std::cos(cone)), lm::mul(side, std::sin(cone))));
                }
            }
        }
    }

    // Positions, then relax this cluster (its focus anchors it).
    std::vector<Item> items;
    for (const Uuid& n : comp) {
        const int h = hop.at(n);
        const Vec3& d = dir.at(n);
        Vec3 p = lm::mul(d, rad[h]);
        if (c.o.mode == Mode::Rings) p.z = h * c.o.dz;
        Item it;
        it.at = it.target = p;
        it.size = s.size.at(n);
        it.fixed = n == focus;
        it.shell = c.o.mode == Mode::Plane || h == 0 ? -1 : rad[h];
        items.push_back(it);
        s.hop[n] = h;
        if (it.shell > 0) s.shell[n] = it.shell;
    }
    s.overlaps += relax(items, c.o.mode, c.o.gap, c.o.iterations);
    for (std::size_t k = 0; k < comp.size(); ++k) s.local[comp[k]] = items[k].at;
}

// Plane: islands packed in rows, in creation order; the first island's focus
// stays at the origin, so adding an island never moves the first one.
void Layout::pack_components(const Ctx& c, Scope& s, const std::vector<std::vector<Uuid>>& comps) {
    if (comps.size() < 2) return;
    struct Box { double x0, y0, x1, y1; };
    std::vector<Box> boxes;
    double area = 0, widest = 0;
    const double g = c.o.dr;   // island to island
    for (const auto& comp : comps) {
        Box b{1e300, 1e300, -1e300, -1e300};
        for (const Uuid& n : comp) {
            const Vec3& p = s.local.at(n);
            const Extent& e = s.size.at(n);
            b.x0 = std::min(b.x0, p.x - e.w / 2); b.x1 = std::max(b.x1, p.x + e.w / 2);
            b.y0 = std::min(b.y0, p.y - e.h / 2); b.y1 = std::max(b.y1, p.y + e.h / 2);
        }
        boxes.push_back(b);
        area += (b.x1 - b.x0 + g) * (b.y1 - b.y0 + g);
        widest = std::max(widest, b.x1 - b.x0);
    }
    const double row_w = std::max(widest, 1.6 * std::sqrt(area));
    // The first island keeps its own origin; the rest follow it in rows.
    double x = boxes[0].x0, y = boxes[0].y0, row_h = 0;
    for (std::size_t k = 0; k < comps.size(); ++k) {
        const Box& b = boxes[k];
        const double w = b.x1 - b.x0, h = b.y1 - b.y0;
        if (k > 0 && x + w > boxes[0].x0 + row_w) { x = boxes[0].x0; y += row_h + g; row_h = 0; }
        const Vec3 shift{x - b.x0, y - b.y0, 0};
        for (const Uuid& n : comps[k]) s.local[n] = lm::add(s.local.at(n), shift);
        x += w + g;
        row_h = std::max(row_h, h);
    }
}

// Sphere / Rings: what the focus cannot reach sits on one far shell (R4.6),
// evenly spread, hop -1.
void Layout::unreached_shell(const Ctx& c, Scope& s, const std::vector<Uuid>& lost) {
    if (lost.empty()) return;
    double outer = 0;
    int deepest = 0;
    for (const auto& [n, r] : s.shell) outer = std::max(outer, r);
    for (const auto& [n, h] : s.hop) deepest = std::max(deepest, h);
    double room = 0, big = 0;
    for (const Uuid& n : lost) {
        const auto& e = s.size.at(n);
        const double a = (e.w + e.h) / 2 + c.o.gap;
        room += c.o.mode == Mode::Sphere ? a * a : a;
        big = std::max(big, std::max(e.w, e.h));
    }
    const double need = c.o.mode == Mode::Sphere ? 1.15 * std::sqrt(room / (4 * lm::kPi)) : room / (2 * lm::kPi);
    const double R = std::max(outer + 2 * std::max(c.o.dr, big + c.o.gap), need);
    const int n = static_cast<int>(lost.size());
    const auto fib = fibonacci(n);
    std::vector<Item> items;
    for (int k = 0; k < n; ++k) {
        Vec3 d;
        if (c.o.mode == Mode::Sphere) d = fib[k];
        else { const double t = 2 * lm::kPi * k / n; d = {std::cos(t), std::sin(t), 0}; }
        Vec3 p = lm::mul(d, R);
        if (c.o.mode == Mode::Rings) p.z = (deepest + 2) * c.o.dz;
        Item it;
        it.at = it.target = p;
        it.size = s.size.at(lost[k]);
        it.shell = R;
        items.push_back(it);
    }
    s.overlaps += relax(items, c.o.mode, c.o.gap, c.o.iterations);
    for (int k = 0; k < n; ++k) { s.local[lost[k]] = items[k].at; s.shell[lost[k]] = R; }
}

}  // namespace noodle::model
