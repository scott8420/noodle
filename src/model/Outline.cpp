#include "model/Outline.hpp"
#include "model/Layout.hpp"

#include <algorithm>
#include <deque>
#include <functional>

// Outline.cpp -- see the header. One pass per level: BFS from each cluster's
// root over the level's lifted threads, parent = the heaviest neighbour one
// hop nearer, then the levels are hung under their containers.

namespace noodle::model::outline {

std::vector<Uuid> Tree::order() const {
    std::vector<Uuid> out;
    std::function<void(const Uuid&)> walk = [&](const Uuid& at) {
        auto it = kids.find(at);
        if (it == kids.end()) return;
        for (const Uuid& k : it->second) { out.push_back(k); walk(k); }
    };
    walk("");
    return out;
}

int Tree::depth(const Uuid& id) const {
    int d = 0;
    for (auto it = parent.find(id); it != parent.end() && !it->second.empty() && d < 1024; it = parent.find(it->second)) ++d;
    return d;
}

Tree build(const Map& m, const ViewId& view) {
    const Layout::Graph g = Layout::graph(m, view);
    Tree t;
    t.kids[""];
    std::map<Uuid, std::int64_t> ord;
    for (const Idea* i : m.ideas()) ord[i->id] = i->order;
    const auto by_order = [&](const Uuid& a, const Uuid& b) { return ord[a] < ord[b]; };

    // Each level: thread-children per idea, and the level's roots.
    std::map<Uuid, std::vector<Uuid>> thread_kids;
    std::map<Uuid, std::vector<Uuid>> level_roots;
    for (const auto& [lid, l] : g.levels) {
        for (std::size_t c = 0; c < l.comps.size(); ++c) {
            const Uuid& root = l.roots[c];
            std::map<Uuid, int> hop{{root, 0}};
            std::deque<Uuid> q{root};
            while (!q.empty()) {
                const Uuid at = q.front();
                q.pop_front();
                auto it = l.adj.find(at);
                if (it == l.adj.end()) continue;
                for (const auto& [n, w] : it->second)
                    if (hop.emplace(n, hop[at] + 1).second) q.push_back(n);
            }
            for (const Uuid& n : l.comps[c]) {
                t.hop[n] = hop.contains(n) ? hop[n] : -1;
                t.reached[n] = (c == 0);
                t.member[n] = false;
                if (n == root) continue;
                // Parent: one hop nearer, heaviest thread, then creation order.
                Uuid best;
                double bw = -1;
                for (const auto& [x, w] : l.adj.at(n)) {
                    if (!hop.contains(x) || hop[x] != hop[n] - 1) continue;
                    if (w > bw || (w == bw && ord[x] < ord[best])) { best = x; bw = w; }
                }
                thread_kids[best].push_back(n);
                t.parent[n] = best;
            }
            level_roots[lid].push_back(root);
        }
    }
    for (auto& [id, v] : thread_kids) std::sort(v.begin(), v.end(), by_order);

    // Hang it together: a level's roots go under its container (members
    // first), the top level's are the outline's roots.
    for (const auto& [lid, l] : g.levels) {
        if (l.nodes.empty()) continue;
        for (const Uuid& n : l.nodes) t.kids[n];   // every shown idea has an entry
    }
    t.kids[""] = level_roots[""];
    for (const auto& [lid, roots] : level_roots) {
        for (const Uuid& r : roots) {
            t.parent[r] = lid;
            t.member[r] = !lid.empty();
        }
        if (lid.empty()) continue;
        auto& k = t.kids[lid];
        k.insert(k.begin(), roots.begin(), roots.end());
    }
    for (const auto& [id, v] : thread_kids) {
        auto& k = t.kids[id];
        k.insert(k.end(), v.begin(), v.end());
    }
    // Members of a level that are not its roots are already hung by thread;
    // their `member` flag stays false (inside the same container as their parent).
    if (auto it = g.levels.find(""); it != g.levels.end()) t.focus = it->second.focus;
    return t;
}

std::map<Kind, int> kind_counts(const Map& m) {
    std::map<Kind, int> n;
    for (Kind k : kAllKinds) n[k] = 0;
    for (const Idea* i : m.ideas()) ++n[i->kind];
    return n;
}

int hidden_count(const Map& m, const ViewId& view) {
    const Filter& f = m.view(view).filter;
    int n = 0;
    for (const Idea* i : m.ideas()) if (!f.shows(i->kind)) ++n;
    return n;
}

Filter everything() { return {}; }
Filter cores_only() { Filter f; f.hidden = {Kind::Part, Kind::Embellishment}; return f; }
Filter no_embellishments() { Filter f; f.hidden = {Kind::Embellishment}; return f; }

}  // namespace noodle::model::outline
