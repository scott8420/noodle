#include "model/CanvasGeom.hpp"

#include <algorithm>
#include <cmath>

namespace noodle::model::canvas {

namespace {

Rect centred(const Vec3& c, Size sz) { return {c.x - sz.w / 2, c.y - sz.h / 2, sz.w, sz.h}; }

Rect unite(const Rect& a, const Rect& b) {
    const double x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
    const double x1 = std::max(a.x + a.w, b.x + b.w), y1 = std::max(a.y + a.h, b.y + b.h);
    return {x0, y0, x1 - x0, y1 - y0};
}

Size size_of(const Idea& i, const SizeFn& size) {
    if (i.kind == Kind::Container) return {kEmptyW, kEmptyH};
    return size(i);
}

bool free_at(const Scene& s, const Rect& r) {
    for (const auto& id : s.blocks)
        if (auto it = s.box.find(id); it != s.box.end() && it->second.overlaps(r, 16)) return false;
    return true;
}

// Eight directions: right, down, left, up first (a writer's map spreads out
// like a plus before it fills the corners), then the diagonals.
constexpr double kDirs[8][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1},
                                {0.7071, 0.7071}, {-0.7071, 0.7071}, {-0.7071, -0.7071}, {0.7071, -0.7071}};

}  // namespace

int Scene::depth_of(const Uuid& id, const Map& m) const {
    int d = 0;
    for (const Idea* i = m.idea(id); i && !i->container.empty() && d < 64; i = m.idea(i->container)) ++d;
    return d;
}

Vec3 free_spot(const Scene& s, const Vec3& anchor, Size sz) {
    for (double scale : {1.0, 1.6, 2.2, 3.0}) {
        const double rx = kRing * scale + sz.w / 2, ry = kRing * 0.6 * scale + sz.h / 2;
        for (const auto& d : kDirs) {
            const Vec3 c{anchor.x + d[0] * rx, anchor.y + d[1] * ry, 0};
            if (free_at(s, centred(c, sz))) return c;
        }
    }
    return {anchor.x + kRing * 4, anchor.y, 0};
}

Scene arrange(const Map& m, const ViewId& v, const SizeFn& size, const std::map<Uuid, Vec3>& held) {
    Scene s;
    const Filter& filter = m.view(v).filter;
    std::vector<const Idea*> shown;
    for (const Idea* i : m.ideas())
        if (filter.shows(i->kind)) shown.push_back(i);

    // 1. SEED every idea, in creation order, as if nothing were pinned: around
    //    the neighbour on its oldest thread, else beside a seeded sibling / its
    //    container, else on a row. The seed reads structure only, never pins,
    //    so dragging one idea (pinning it) never moves the ones you didn't
    //    touch, and an idea's seed depends only on ideas made before it.
    Scene seed;
    int row = 0;
    for (const Idea* i : shown) {
        const Size sz = size_of(*i, size);
        // The anchor is the neighbour on its OLDEST thread (usually the one it
        // was made off): a thread added later, or a weight changed, never
        // re-anchors it -- so the seed stays put while the map grows.
        std::optional<Vec3> anchor;
        std::int64_t oldest = 0;
        for (const Thread* t : m.threads_of(i->id)) {
            const Uuid& other = t->a == i->id ? t->b : t->a;
            if (auto it = seed.at.find(other); it != seed.at.end() && (!anchor || t->order < oldest)) {
                oldest = t->order;
                anchor = it->second;
            }
        }
        if (!anchor && !i->container.empty()) {
            for (const Idea* sib : m.members(i->container))
                if (auto it = seed.at.find(sib->id); it != seed.at.end()) { anchor = it->second; break; }
            if (!anchor)
                if (auto it = seed.at.find(i->container); it != seed.at.end()) anchor = it->second;
        }
        Vec3 c;
        if (anchor) {
            c = free_spot(seed, *anchor, sz);
        } else {
            c = {row++ * kRowGap, 0, 0};
            if (!free_at(seed, centred(c, sz))) c = free_spot(seed, c, sz);
        }
        seed.at[i->id] = c;
        if (i->kind != Kind::Container) {
            seed.box[i->id] = centred(c, sz);
            seed.blocks.push_back(i->id);
        }
    }
    // 2. A pin wins: the hand put it there. Everything else sits at its seed.
    for (const Idea* i : shown) {
        Vec3 c;
        if (auto p = m.pin(v, i->id)) c = *p;
        else { c = seed.at.at(i->id); s.provisional.insert(i->id); }
        s.at[i->id] = c;
        if (i->kind != Kind::Container) {
            s.box[i->id] = centred(c, size_of(*i, size));
            s.blocks.push_back(i->id);
        }
    }
    // Blocks draw in creation order whatever placed them.
    std::sort(s.blocks.begin(), s.blocks.end(), [&](const Uuid& a, const Uuid& b) {
        return m.idea(a)->order < m.idea(b)->order;
    });

    // 3. Frames, deepest first, so an outer frame can wrap an inner one.
    std::vector<const Idea*> boxes;
    for (const Idea* i : shown) if (i->kind == Kind::Container) boxes.push_back(i);
    std::stable_sort(boxes.begin(), boxes.end(), [&](const Idea* a, const Idea* b) {
        return s.depth_of(a->id, m) > s.depth_of(b->id, m);
    });
    for (const Idea* c : boxes) {
        std::optional<Rect> u;
        for (const Idea* mem : m.members(c->id)) {
            auto it = s.box.find(mem->id);
            if (it == s.box.end()) continue;                                   // hidden by the filter
            Rect r = it->second;
            if (auto h = held.find(mem->id); h != held.end() && !held.contains(c->id)) {
                // Being dragged out of (or within) this frame: it counts where it
                // was at the press, so the frame holds still under the drag.
                r.x = h->second.x - r.w / 2;
                r.y = h->second.y - r.h / 2;
            }
            u = u ? unite(*u, r) : r;
        }
        if (u) s.box[c->id] = {u->x - kPad, u->y - kPad - kBanner, u->w + 2 * kPad, u->h + 2 * kPad + kBanner};
        else   s.box[c->id] = centred(s.at[c->id], {kEmptyW, kEmptyH});
    }
    for (auto it = boxes.rbegin(); it != boxes.rend(); ++it) s.frames.push_back((*it)->id);
    return s;
}

Uuid hit(const Scene& s, const Map& m, double x, double y) {
    for (auto it = s.blocks.rbegin(); it != s.blocks.rend(); ++it)
        if (s.box.at(*it).contains(x, y)) return *it;
    Uuid best;
    int depth = -1;
    for (const auto& f : s.frames) {
        const int d = s.depth_of(f, m);
        if (d > depth && s.box.at(f).contains(x, y)) { best = f; depth = d; }
    }
    return best;
}

Uuid drop_target(const Scene& s, const Map& m, double x, double y, const std::set<Uuid>& moving) {
    Uuid best;
    int depth = -1;
    for (const auto& f : s.frames) {
        bool mine = false;
        for (const auto& mv : moving) if (m.within(f, mv)) { mine = true; break; }
        if (mine) continue;
        const int d = s.depth_of(f, m);
        if (d > depth && s.box.at(f).contains(x, y)) { best = f; depth = d; }
    }
    return best;
}

std::vector<Uuid> inside(const Scene& s, const Map& m, const Rect& r) {
    std::vector<Uuid> out;
    for (const Idea* i : m.ideas()) {
        auto it = s.box.find(i->id);
        if (it == s.box.end()) continue;
        const Rect& b = it->second;
        if (b.x >= r.x && b.y >= r.y && b.x + b.w <= r.x + r.w && b.y + b.h <= r.y + r.h) out.push_back(i->id);
    }
    return out;
}

}  // namespace noodle::model::canvas
