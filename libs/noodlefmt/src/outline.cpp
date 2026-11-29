// outline.cpp -- the outline: Noodle's reading of a map from a focus. The
// rules are in the header; this is the same reading as Noodle's Outline view
// (model::Layout::graph + model::outline::build), and Noodle's selftest holds
// the two equal on every map it tries.
#include "noodlefmt/noodlefmt.hpp"

#include <algorithm>
#include <deque>
#include <functional>

namespace noodlefmt {

namespace {

struct Level {
    std::string                                       id;      // "" = the top level
    std::vector<std::string>                          nodes;   // creation order
    std::map<std::string, std::map<std::string, double>> adj;  // lifted threads, weights summed
};

struct Ctx {
    const Map&                          m;
    std::string                         want;        // the requested focus ("" = the map's)
    std::map<std::string, const Idea*>  by_id;
    std::map<std::string, std::int64_t> ord;
    std::map<std::string, std::string>  scope_of;    // shown idea -> its level
    std::map<std::string, Level>        levels;
};

std::string pick_focus(const Ctx& c, const Level& l, const std::vector<std::string>& among) {
    if (among.empty()) return {};
    const std::set<std::string> in(among.begin(), among.end());
    std::string x = c.want.empty() ? c.m.focus : c.want;
    for (int guard = 0; !x.empty() && guard < 64 && c.scope_of.contains(x); ++guard) {
        if (c.scope_of.at(x) == l.id && in.contains(x)) return x;
        x = c.scope_of.at(x);
    }
    for (const std::string& id : among)
        if (auto it = c.by_id.find(id); it != c.by_id.end() && it->second->kind == Kind::Core) return id;
    std::string best = among.front();
    double most = -1;
    for (const std::string& id : among) {
        double w = 0;
        if (auto it = l.adj.find(id); it != l.adj.end()) for (const auto& [n, k] : it->second) w += k;
        if (w > most) { most = w; best = id; }
    }
    return best;
}

std::vector<std::vector<std::string>> components(const Level& l) {
    std::map<std::string, int> idx;
    for (std::size_t k = 0; k < l.nodes.size(); ++k) idx[l.nodes[k]] = int(k);
    std::set<std::string> seen;
    std::vector<std::vector<std::string>> comps;
    for (const std::string& n : l.nodes) {
        if (seen.contains(n)) continue;
        std::vector<std::string> comp;
        std::deque<std::string> q{n};
        seen.insert(n);
        while (!q.empty()) {
            const std::string at = q.front();
            q.pop_front();
            comp.push_back(at);
            if (auto it = l.adj.find(at); it != l.adj.end())
                for (const auto& [x, w] : it->second) if (seen.insert(x).second) q.push_back(x);
        }
        std::sort(comp.begin(), comp.end(), [&](const std::string& a, const std::string& b) { return idx[a] < idx[b]; });
        comps.push_back(std::move(comp));
    }
    return comps;
}

}  // namespace

std::vector<Row> outline(const Map& m, std::string_view focus, const std::set<Kind>& hidden) {
    Ctx c{m, std::string(focus), {}, {}, {}, {}};
    std::int64_t n_ord = 0;
    for (const Idea& i : m.ideas) { c.by_id[i.id] = &i; c.ord[i.id] = ++n_ord; }
    const auto shown = [&](const Idea* i) { return i && !hidden.contains(i->kind); };
    const auto idea = [&](const std::string& id) -> const Idea* {
        auto it = c.by_id.find(id);
        return it == c.by_id.end() ? nullptr : it->second;
    };

    // Levels: an idea's level is its nearest SHOWN container.
    std::vector<const Idea*> list;
    for (const Idea& i : m.ideas) if (shown(&i)) list.push_back(&i);
    for (const Idea* i : list) {
        std::string s;
        int guard = 0;
        for (const Idea* p = idea(i->container); p && guard < 64; p = idea(p->container), ++guard)
            if (shown(p)) { s = p->id; break; }
        c.scope_of[i->id] = s;
    }
    c.levels[""].id = "";
    for (const Idea* i : list) if (i->kind == Kind::Container) c.levels[i->id].id = i->id;
    for (const Idea* i : list) c.levels[c.scope_of[i->id]].nodes.push_back(i->id);

    // Lift each thread to the level where its two ends' chains meet.
    const auto chain = [&](std::string x) {
        std::vector<std::string> v;
        for (int guard = 0; !x.empty() && guard < 64; ++guard) { v.push_back(x); x = c.scope_of.at(x); }
        return v;
    };
    for (const Thread& t : m.threads) {
        if (!c.scope_of.contains(t.a) || !c.scope_of.contains(t.b)) continue;
        const auto ca = chain(t.a), cb = chain(t.b);
        for (const std::string& u : ca) {
            const std::string& s = c.scope_of.at(u);
            const auto v = std::find_if(cb.begin(), cb.end(), [&](const std::string& x) { return c.scope_of.at(x) == s; });
            if (v == cb.end()) continue;
            if (u != *v) {
                auto& l = c.levels.at(s);
                l.adj[u][*v] += t.weight;
                l.adj[*v][u] += t.weight;
            }
            break;
        }
    }

    // Each level: BFS from each cluster's root; parent = one hop nearer,
    // heaviest thread, then creation order.
    std::map<std::string, std::vector<std::string>> kids;     // "" = the roots
    std::map<std::string, std::string> parent;
    std::map<std::string, bool> reached, member;
    std::map<std::string, std::vector<std::string>> thread_kids, level_roots;
    for (const auto& [lid, l] : c.levels) {
        if (l.nodes.empty()) continue;
        const std::string focus_here = pick_focus(c, l, l.nodes);
        auto comps = components(l);
        const auto mine = std::find_if(comps.begin(), comps.end(), [&](const std::vector<std::string>& v) {
            return std::find(v.begin(), v.end(), focus_here) != v.end();
        });
        if (mine != comps.end() && mine != comps.begin()) std::rotate(comps.begin(), mine, mine + 1);
        for (std::size_t k = 0; k < comps.size(); ++k) {
            const std::string root = k == 0 ? focus_here : pick_focus(c, l, comps[k]);
            std::map<std::string, int> hop{{root, 0}};
            std::deque<std::string> q{root};
            while (!q.empty()) {
                const std::string at = q.front();
                q.pop_front();
                auto it = l.adj.find(at);
                if (it == l.adj.end()) continue;
                for (const auto& [x, w] : it->second)
                    if (hop.emplace(x, hop[at] + 1).second) q.push_back(x);
            }
            for (const std::string& n : comps[k]) {
                reached[n] = (k == 0);
                member[n] = false;
                if (n == root) continue;
                std::string best;
                double bw = -1;
                for (const auto& [x, w] : l.adj.at(n)) {
                    if (!hop.contains(x) || hop[x] != hop[n] - 1) continue;
                    if (w > bw || (w == bw && c.ord[x] < c.ord[best])) { best = x; bw = w; }
                }
                thread_kids[best].push_back(n);
                parent[n] = best;
            }
            level_roots[lid].push_back(root);
        }
    }
    const auto by_order = [&](const std::string& a, const std::string& b) { return c.ord[a] < c.ord[b]; };
    for (auto& [id, v] : thread_kids) std::sort(v.begin(), v.end(), by_order);

    // Hang it together: a container's level roots first (they are inside it),
    // then what hangs off it by threads.
    kids[""] = level_roots[""];
    for (const auto& [lid, roots] : level_roots) {
        for (const std::string& r : roots) {
            parent[r] = lid;
            member[r] = !lid.empty();
        }
        if (lid.empty()) continue;
        auto& k = kids[lid];
        k.insert(k.begin(), roots.begin(), roots.end());
    }
    for (const auto& [id, v] : thread_kids) {
        auto& k = kids[id];
        k.insert(k.end(), v.begin(), v.end());
    }

    std::vector<Row> rows;
    std::function<void(const std::string&, int)> walk = [&](const std::string& at, int depth) {
        auto it = kids.find(at);
        if (it == kids.end() || depth > 1024) return;
        for (const std::string& k : it->second) {
            rows.push_back(Row{idea(k), depth, parent[k], reached[k], member[k]});
            walk(k, depth + 1);
        }
    };
    walk("", 0);
    return rows;
}

}  // namespace noodlefmt
