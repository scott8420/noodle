#include "model/Layout.hpp"
#include "LayoutMath.hpp"

#include <algorithm>

// Layout_containers.cpp -- the recursion (index: Layout.hpp).
//
// ARCHITECTURE "Containers lay out recursively": inside a container the same
// shells run on its members around its own local focus (the map's focus if it
// is inside, else its first Core, else its most-threaded member). Deepest
// containers go first, so a container's FRAME -- its content plus padding (and
// in Plane the banner strip on top) -- is known when its parent scope lays it
// out as one block. In the top-down pass the members follow the frame.

namespace noodle::model {

std::vector<Uuid> Layout::deepest_first(const Ctx& c) {
    std::vector<std::pair<int, Uuid>> order;
    for (const auto& [id, s] : c.scopes) {
        if (id.empty()) continue;
        int d = 0;
        for (Uuid x = id; !x.empty() && d < 64; x = c.scope_of.at(x)) ++d;
        order.push_back({d, id});
    }
    // Deepest first; equal depth in creation order (scopes are only read
    // after their own children, so any fixed order would do -- this one reads well).
    std::stable_sort(order.begin(), order.end(), [&](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first > b.first;
        return c.m.idea(a.second)->order < c.m.idea(b.second)->order;
    });
    std::vector<Uuid> out;
    for (const auto& [d, id] : order) out.push_back(id);
    out.push_back("");
    return out;
}

Layout::Extent Layout::frame_of(const Ctx& c, const Scope& s) {
    if (s.nodes.empty()) return c.o.empty;
    if (c.o.mode == Mode::Sphere) {
        const double d = std::max({s.hi.x - s.lo.x, s.hi.y - s.lo.y, s.hi.z - s.lo.z}) + 2 * c.o.pad;
        return {d, d};
    }
    return {s.hi.x - s.lo.x + 2 * c.o.pad, s.hi.y - s.lo.y + 2 * c.o.pad + c.o.banner};
}

// A member's offset from its frame's centre. The frame is the content's box
// grown by pad all round and by the banner on top, so the content sits
// banner/2 below the frame's centre.
Vec3 Layout::member_offset(const Ctx& c, const Scope& s, const Vec3& local) {
    const Vec3 mid = lm::mul(lm::add(s.lo, s.hi), 0.5);
    Vec3 off = lm::sub(local, mid);
    if (c.o.mode != Mode::Sphere) off.y += c.o.banner / 2;
    return off;
}

}  // namespace noodle::model
