#include "model/Hops.hpp"

#include <algorithm>
#include <deque>

namespace noodle::model {

std::map<Uuid, int> hops_from(const Map& m, const std::vector<Uuid>& sources) {
    // Adjacency once, so BFS is O(ideas + threads).
    std::map<Uuid, std::vector<Uuid>> adj;
    for (auto* t : m.threads()) {
        adj[t->a].push_back(t->b);
        adj[t->b].push_back(t->a);
    }
    std::map<Uuid, int> hop;
    std::deque<Uuid> q;
    for (const auto& s : sources)
        if (m.idea(s) && hop.emplace(s, 0).second) q.push_back(s);
    while (!q.empty()) {
        const Uuid at = q.front();
        q.pop_front();
        const int d = hop[at];
        for (const auto& n : adj[at])
            if (hop.emplace(n, d + 1).second) q.push_back(n);
    }
    return hop;
}

std::optional<int> hops_to_core(const Map& m, const Uuid& idea) {
    std::vector<Uuid> cores;
    for (auto* i : m.ideas()) if (i->kind == Kind::Core) cores.push_back(i->id);
    const auto hop = hops_from(m, cores);
    const auto it = hop.find(idea);
    if (it == hop.end()) return std::nullopt;
    return it->second;
}

std::vector<Uuid> parents(const Map& m, const Uuid& focus, const Uuid& idea) {
    const auto hop = hops_from(m, {focus});
    const auto me = hop.find(idea);
    if (me == hop.end() || me->second == 0) return {};
    std::vector<const Thread*> up;
    for (auto* t : m.threads_of(idea)) {
        const Uuid other = t->a == idea ? t->b : t->a;
        const auto it = hop.find(other);
        if (it != hop.end() && it->second == me->second - 1) up.push_back(t);
    }
    std::stable_sort(up.begin(), up.end(), [](auto* a, auto* b) { return a->weight > b->weight; });
    std::vector<Uuid> out;
    for (auto* t : up) out.push_back(t->a == idea ? t->b : t->a);
    return out;
}

Kind guess_kind(const Map& m, const Uuid& from) {
    const Idea* f = from.empty() ? nullptr : m.idea(from);
    if (!f) return Kind::Core;
    if (f->kind == Kind::Container) return Kind::Part;
    const auto d = hops_to_core(m, from);
    if (!d) return Kind::Part;
    return *d + 1 <= 1 ? Kind::Part : Kind::Embellishment;
}

}  // namespace noodle::model
