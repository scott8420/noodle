#include "model/Layout.hpp"
#include "LayoutMath.hpp"

#include <algorithm>
#include <deque>
#include <set>

// Layout.cpp -- the entry: scopes, lifted threads, hops, the focus rule, and
// the top-down pass where pins win. Directions are Layout_shells.cpp, overlap
// removal Layout_tidy.cpp, containers Layout_containers.cpp (index: Layout.hpp).

namespace noodle::model {

Layout::Options Layout::plane(const ViewId& v, ExtentFn extent, double pad, double banner, Extent empty) {
    Options o;
    o.mode = Mode::Plane;
    o.view = v;
    o.extent = std::move(extent);
    o.dr = 170;          // canvas pixels: a block's width and a breath between shells
    o.gap = 16;          // the clearance free_spot keeps too
    o.pad = pad;
    o.banner = banner;
    o.empty = empty;
    o.iterations = 150;
    return o;
}

Layout::Extent Layout::extent_of(const Ctx& c, const Idea& i) {
    if (!c.o.extent) return {1, 1};
    const Extent e = c.o.extent(i);
    return {std::max(e.w, 1e-6), std::max(e.h, 1e-6)};
}

void Layout::build_scopes(Ctx& c) {
    const Filter* filter = c.o.view.empty() ? nullptr : &c.m.view(c.o.view).filter;
    const auto shown = [&](const Idea* i) { return i && (!filter || filter->shows(i->kind)); };

    std::vector<const Idea*> list;
    for (const Idea* i : c.m.ideas()) if (shown(i)) list.push_back(i);

    // An idea's scope is its nearest SHOWN container: a hidden container's
    // members lay out one level up, as if it were not there.
    for (const Idea* i : list) {
        Uuid s;
        int guard = 0;
        for (const Idea* p = c.m.idea(i->container); p && guard < 64; p = c.m.idea(p->container), ++guard)
            if (shown(p)) { s = p->id; break; }
        c.scope_of[i->id] = s;
    }
    c.scopes[""].id = "";
    for (const Idea* i : list) if (i->kind == Kind::Container) c.scopes[i->id].id = i->id;
    for (const Idea* i : list) c.scopes[c.scope_of[i->id]].nodes.push_back(i->id);

    // Lift every thread to the one scope where its two ends' chains meet.
    const auto chain = [&](Uuid x) {
        std::vector<Uuid> v;
        for (int guard = 0; !x.empty() && guard < 64; ++guard) { v.push_back(x); x = c.scope_of.at(x); }
        return v;
    };
    for (const Thread* t : c.m.threads()) {
        if (!c.scope_of.contains(t->a) || !c.scope_of.contains(t->b)) continue;   // an end is hidden
        const auto ca = chain(t->a), cb = chain(t->b);
        for (const Uuid& u : ca) {
            const Uuid& s = c.scope_of.at(u);
            const auto v = std::find_if(cb.begin(), cb.end(), [&](const Uuid& x) { return c.scope_of.at(x) == s; });
            if (v == cb.end()) continue;
            if (u != *v) {   // a thread from a container to its own member is internal: no pull
                auto& sc = c.scopes.at(s);
                sc.adj[u][*v] += t->weight;
                sc.adj[*v][u] += t->weight;
            }
            break;
        }
    }
}

std::map<Uuid, int> Layout::hops(const Scope& s, const Uuid& from) {
    std::map<Uuid, int> hop;
    if (from.empty()) return hop;
    std::deque<Uuid> q{from};
    hop[from] = 0;
    while (!q.empty()) {
        const Uuid at = q.front();
        q.pop_front();
        const auto it = s.adj.find(at);
        if (it == s.adj.end()) continue;
        for (const auto& [n, w] : it->second)
            if (hop.emplace(n, hop[at] + 1).second) q.push_back(n);
    }
    return hop;
}

// The focus of a scope (or of one cluster in it), first that applies:
//   1. the requested / the map's focus, or the member that holds it;
//   2. the first Core, in creation order;
//   3. the most-threaded (summed weight), earliest on a tie;
//   4. the first.
Uuid Layout::pick_focus(const Ctx& c, const Scope& s, const std::vector<Uuid>& among) {
    if (among.empty()) return {};
    const std::set<Uuid> in(among.begin(), among.end());
    Uuid x = c.o.focus.empty() ? c.m.focus() : c.o.focus;
    for (int guard = 0; !x.empty() && guard < 64 && c.scope_of.contains(x); ++guard) {
        if (c.scope_of.at(x) == s.id && in.contains(x)) return x;
        x = c.scope_of.at(x);
    }
    for (const Uuid& id : among)
        if (const Idea* i = c.m.idea(id); i && i->kind == Kind::Core) return id;
    Uuid best = among.front();
    double most = -1;
    for (const Uuid& id : among) {
        double w = 0;
        if (auto it = s.adj.find(id); it != s.adj.end()) for (const auto& [n, k] : it->second) w += k;
        if (w > most) { most = w; best = id; }
    }
    return best;
}

// Connected clusters, each in creation order, clusters by their first member.
std::vector<std::vector<Uuid>> Layout::components(const Scope& s) {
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
    return comps;
}

// s011: the levels, their lifted threads, focus and clusters -- no positions.
Layout::Graph Layout::graph(const Map& m, const ViewId& view, const Uuid& focus) {
    Options o;
    o.view = view;
    o.focus = focus;
    Ctx c{m, o, {}, {}};
    build_scopes(c);
    Graph g;
    g.scope_of = c.scope_of;
    for (const auto& [id, s] : c.scopes) {
        Level& l = g.levels[id];
        l.nodes = s.nodes;
        l.adj = s.adj;
        if (s.nodes.empty()) continue;
        l.focus = pick_focus(c, s, s.nodes);
        auto comps = components(s);
        const auto mine = std::find_if(comps.begin(), comps.end(), [&](const std::vector<Uuid>& v) {
            return std::find(v.begin(), v.end(), l.focus) != v.end();
        });
        if (mine != comps.end() && mine != comps.begin()) std::rotate(comps.begin(), mine, mine + 1);
        for (const auto& comp : comps) l.roots.push_back(comp == comps.front() ? l.focus : pick_focus(c, s, comp));
        l.comps = std::move(comps);
    }
    return g;
}

Layout::Result Layout::run(const Map& m, const Options& o) {
    Ctx c{m, o, {}, {}};
    build_scopes(c);
    // Bottom-up: a container's frame is known before its own scope lays out.
    for (const Uuid& id : deepest_first(c)) {
        Scope& s = c.scopes.at(id);
        for (const Uuid& n : s.nodes) {
            const Idea& i = *m.idea(n);
            s.size[n] = i.kind == Kind::Container ? frame_of(c, c.scopes.at(n)) : extent_of(c, i);
        }
        shells(c, s);
    }
    Result r;
    place(c, "", {}, r);
    for (const auto& [id, s] : c.scopes) {
        if (!s.focus.empty()) r.focus_of[id] = s.focus;
        r.overlaps += s.overlaps;
    }
    return r;
}

// Top-down: a scope's members go where its shells put them, offset to the
// frame's centre; pinned (and held) ones stay where the hand put them and the
// rest relax around them; then each container's members follow it.
void Layout::place(Ctx& c, const Uuid& scope, const Vec3& origin, Result& r) {
    Scope& s = c.scopes.at(scope);
    std::vector<Item> items;
    bool pins = false;
    for (const Uuid& n : s.nodes) {
        Item it;
        it.target = lm::add(origin, scope.empty() ? s.local.at(n) : member_offset(c, s, s.local.at(n)));
        it.size = s.size.at(n);
        it.at = it.target;
        if (auto h = c.o.held.find(n); h != c.o.held.end()) { it.at = h->second; it.fixed = true; }
        else if (!c.o.view.empty())
            if (auto p = c.m.pin(c.o.view, n)) { it.at = *p; it.fixed = true; }
        pins = pins || it.fixed;
        items.push_back(it);
    }
    if (pins) s.overlaps = relax(items, c.o.mode, c.o.gap, c.o.iterations);
    for (std::size_t k = 0; k < s.nodes.size(); ++k) {
        const Uuid& n = s.nodes[k];
        Placed p;
        p.at = items[k].at;
        p.size = items[k].size;
        p.pinned = items[k].fixed;
        p.scope = scope;
        if (auto h = s.hop.find(n); h != s.hop.end()) p.hop = h->second;
        r.ideas[n] = p;
        if (c.scopes.contains(n)) place(c, n, p.at, r);
    }
}

}  // namespace noodle::model
