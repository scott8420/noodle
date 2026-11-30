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

Layout::Options layout_options(const ViewId& v, const SizeFn& size) {
    return Layout::plane(v, [size](const Idea& i) { const Size z = size(i); return Layout::Extent{z.w, z.h}; },
                         kPad, kBanner, {kEmptyW, kEmptyH});
}

Scene arrange(const Map& m, const ViewId& v, const SizeFn& size, const std::map<Uuid, Vec3>& held,
              const std::map<Uuid, Vec3>* frozen) {
    Scene s;
    const Filter& filter = m.view(v).filter;
    std::vector<const Idea*> shown;
    for (const Idea* i : m.ideas())
        if (filter.shows(i->kind)) shown.push_back(i);

    // 1. Where the layout puts everything -- or, mid-drag, where it all was at
    //    the press (an idea the snapshot lacks means it is stale: lay out).
    std::map<Uuid, Vec3> placed;
    bool use_frozen = frozen != nullptr;
    if (use_frozen)
        for (const Idea* i : shown) if (!frozen->contains(i->id)) { use_frozen = false; break; }
    if (use_frozen) {
        placed = *frozen;
    } else {
        Layout::Options o = layout_options(v, size);
        o.held = held;
        const auto r = Layout::run(m, o);
        for (const auto& [id, p] : r.ideas) { placed[id] = p.at; s.hop[id] = p.hop; }
    }
    // 2. A pin wins: the hand put it there.
    for (const Idea* i : shown) {
        Vec3 c;
        if (auto p = m.pin(v, i->id)) c = *p;
        else { c = placed.at(i->id); s.provisional.insert(i->id); }
        s.at[i->id] = c;
        if (!s.hop.contains(i->id)) s.hop[i->id] = -1;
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

Rect card_spot(const Rect& block, double cw, double ch, double vw, double vh) {
    double x = block.x + block.w + 14, y = block.y;
    if (x + cw > vw - 8) x = block.x - 14 - cw;   // no room on the right: the left
    x = std::clamp(x, 8.0, std::max(8.0, vw - cw - 8));
    y = std::clamp(y, 8.0, std::max(8.0, vh - ch - 8));
    return {x, y, cw, ch};
}

Rect extent(const Scene& s, double pad) {
    if (s.box.empty()) return {0, 0, 0, 0};
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const auto& [id, b] : s.box) {
        x0 = std::min(x0, b.x); y0 = std::min(y0, b.y);
        x1 = std::max(x1, b.x + b.w); y1 = std::max(y1, b.y + b.h);
    }
    return {x0 - pad, y0 - pad, x1 - x0 + 2 * pad, y1 - y0 + 2 * pad};
}

// ── s014: pictures ──────────────────────────────────────────────────────────

Size thumb_fit(double iw, double ih, double max_w, double max_h) {
    if (!(iw > 0) || !(ih > 0) || !(max_w > 0) || !(max_h > 0)) return {0, 0};
    const double k = std::min({max_w / iw, max_h / ih, 3.0});
    return {std::max(1.0, std::round(iw * k)), std::max(1.0, std::round(ih * k))};
}

Size block_for(Size text, Shape s, std::optional<Size> thumb) {
    // The content: the title alone, or the picture stacked over it.
    double w = text.w, h = text.h;
    const bool pic = thumb && thumb->w > 0 && thumb->h > 0;
    if (pic) {
        w = std::max(w, thumb->w);
        h = text.h + kThumbGap + thumb->h;
    }
    Size out;
    switch (s) {
        case Shape::Rect:  out = {w + 26.0, h + 16.0}; break;
        case Shape::Cloud: out = pic ? Size{w * 1.30 + 52.0, h * 1.25 + 38.0} : Size{w + 52.0, h + 38.0}; break;
        case Shape::Globe: {
            // Text alone: the s003 rule. A picture is a rectangle, so the
            // circle must hold its corners: the diagonal, plus a margin.
            const double d = pic ? std::hypot(w, h) + 20.0 : std::max(w + 30.0, h + 30.0) * 1.04;
            out = {d, d};
            break;
        }
        case Shape::Sphere:
            // Corners rounded at 42% of the short side: give a picture room.
            out = pic ? Size{w + 48.0, h + 40.0} : Size{w + 32.0, h + 20.0};
            break;
        default:           out = {w + 32.0, h + 20.0}; break;
    }
    out.w = std::max(out.w, 72.0);
    out.h = std::max(out.h, 34.0);
    return out;
}

BlockParts block_parts(const Rect& b, Size text, std::optional<Size> thumb) {
    BlockParts p;
    if (!thumb || !(thumb->w > 0) || !(thumb->h > 0)) {
        p.thumb = {b.cx(), b.cy(), 0, 0};
        p.title_cy = b.cy();
        return p;
    }
    const double stack = thumb->h + kThumbGap + text.h;
    const double top = b.cy() - stack / 2;
    p.thumb = {b.cx() - thumb->w / 2, top, thumb->w, thumb->h};
    p.title_cy = top + thumb->h + kThumbGap + text.h / 2;
    return p;
}

}  // namespace noodle::model::canvas
