#include "model/Map.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <set>

namespace noodle::model {

// ── Ids ─────────────────────────────────────────────────────────────────────

Ids::Ids() {
    std::random_device rd;
    m_rng.seed((static_cast<std::uint64_t>(rd()) << 32) ^ rd());
}

Uuid Ids::next() {
    std::uint64_t hi = m_rng(), lo = m_rng();
    hi = (hi & 0xffffffffffff0fffULL) | 0x0000000000004000ULL;   // version 4
    lo = (lo & 0x3fffffffffffffffULL) | 0x8000000000000000ULL;   // variant 10xx
    char buf[37];
    std::snprintf(buf, sizeof buf, "%08x-%04x-%04x-%04x-%012llx",
                  static_cast<unsigned>(hi >> 32), static_cast<unsigned>((hi >> 16) & 0xffff),
                  static_cast<unsigned>(hi & 0xffff), static_cast<unsigned>(lo >> 48),
                  static_cast<unsigned long long>(lo & 0xffffffffffffULL));
    return buf;
}

bool Ids::valid(const std::string& s) {
    if (s.size() != 36) return false;
    for (std::size_t i = 0; i < 36; ++i) {
        const char c = s[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) { if (c != '-') return false; continue; }
        if (!(std::isdigit(static_cast<unsigned char>(c)) || (c >= 'a' && c <= 'f'))) return false;
    }
    return s[14] == '4' && (s[19] == '8' || s[19] == '9' || s[19] == 'a' || s[19] == 'b');
}

// ── the journal's contract ─────────────────────────────────────────────────

namespace {
// Split "p:<view>|<uuid>".
bool split_pin(const std::string& k, ViewId& v, Uuid& id) {
    const auto bar = k.find('|', 2);
    if (bar == std::string::npos) return false;
    v  = k.substr(2, bar - 2);
    id = k.substr(bar + 1);
    return !v.empty() && !id.empty();
}
}  // namespace

std::optional<Record> Map::get(const Id& k) const {
    if (k.size() < 2 || k[1] != ':') return std::nullopt;
    const std::string rest = k.substr(2);
    switch (k[0]) {
        case 'i': if (auto it = m_ideas.find(rest); it != m_ideas.end()) return Record{it->second}; break;
        case 't': if (auto it = m_threads.find(rest); it != m_threads.end()) return Record{it->second}; break;
        case 'p': {
            ViewId v; Uuid id;
            if (!split_pin(k, v, id)) break;
            const auto vit = m_pins.find(v);
            if (vit == m_pins.end()) break;
            if (auto it = vit->second.find(id); it != vit->second.end()) return Record{Pin{it->second}};
            break;
        }
        case 'm':
            if (k == key::title() && !m_title.empty()) return Record{MapTitle{m_title}};
            break;
    }
    return std::nullopt;
}

void Map::put(const Id& k, const std::optional<Record>& v) {
    if (m_loading == 0 && m_door && !m_door()) ++m_strays;   // the gate
    if (k.size() < 2 || k[1] != ':') { ++m_refused; return; }
    const std::string rest = k.substr(2);
    bool ok = true;
    switch (k[0]) {
        case 'i':
            if (!v) m_ideas.erase(rest);
            else if (auto* p = std::get_if<Idea>(&*v); p && p->id == rest) {
                m_ideas[rest] = *p;
                m_next_order = std::max(m_next_order, p->order + 1);
            } else ok = false;
            break;
        case 't':
            if (!v) m_threads.erase(rest);
            else if (auto* p = std::get_if<Thread>(&*v); p && p->id == rest) {
                m_threads[rest] = *p;
                m_next_order = std::max(m_next_order, p->order + 1);
            } else ok = false;
            break;
        case 'p': {
            ViewId view; Uuid id;
            if (!split_pin(k, view, id)) { ok = false; break; }
            if (!v) {
                if (auto it = m_pins.find(view); it != m_pins.end()) {
                    it->second.erase(id);
                    if (it->second.empty()) m_pins.erase(it);
                }
            } else if (auto* p = std::get_if<Pin>(&*v)) m_pins[view][id] = p->at;
            else ok = false;
            break;
        }
        case 'm':
            if (k != key::title()) { ok = false; break; }
            if (!v) m_title.clear();
            else if (auto* p = std::get_if<MapTitle>(&*v)) m_title = p->text;
            else ok = false;
            break;
        default: ok = false;
    }
    if (!ok) { ++m_refused; return; }
    if (m_changed) m_changed();
}

// ── reading ─────────────────────────────────────────────────────────────────

const Idea* Map::idea(const Uuid& id) const {
    const auto it = m_ideas.find(id);
    return it == m_ideas.end() ? nullptr : &it->second;
}
const Thread* Map::thread(const Uuid& id) const {
    const auto it = m_threads.find(id);
    return it == m_threads.end() ? nullptr : &it->second;
}

std::vector<const Idea*> Map::ideas() const {
    std::vector<const Idea*> out;
    out.reserve(m_ideas.size());
    for (const auto& [id, i] : m_ideas) out.push_back(&i);
    std::stable_sort(out.begin(), out.end(), [](auto* a, auto* b) { return a->order < b->order; });
    return out;
}
std::vector<const Thread*> Map::threads() const {
    std::vector<const Thread*> out;
    out.reserve(m_threads.size());
    for (const auto& [id, t] : m_threads) out.push_back(&t);
    std::stable_sort(out.begin(), out.end(), [](auto* a, auto* b) { return a->order < b->order; });
    return out;
}
std::vector<const Thread*> Map::threads_of(const Uuid& idea) const {
    std::vector<const Thread*> out;
    for (auto* t : threads()) if (t->a == idea || t->b == idea) out.push_back(t);
    return out;
}
const Thread* Map::thread_between(const Uuid& a, const Uuid& b) const {
    for (const auto& [id, t] : m_threads)
        if ((t.a == a && t.b == b) || (t.a == b && t.b == a)) return &t;
    return nullptr;
}
std::vector<Uuid> Map::neighbours(const Uuid& idea) const {
    std::vector<Uuid> out;
    for (auto* t : threads_of(idea)) out.push_back(t->a == idea ? t->b : t->a);
    return out;
}
std::vector<const Idea*> Map::members(const Uuid& container) const {
    std::vector<const Idea*> out;
    for (auto* i : ideas()) if (i->container == container) out.push_back(i);
    return out;
}
std::vector<Uuid> Map::descendants(const Uuid& container) const {
    std::vector<Uuid> out;
    std::vector<Uuid> todo{container};
    std::set<Uuid> seen{container};
    while (!todo.empty()) {
        const Uuid c = todo.back();
        todo.pop_back();
        for (auto* m : members(c)) {
            if (!seen.insert(m->id).second) continue;   // a cycle in a bad file: stop
            out.push_back(m->id);
            todo.push_back(m->id);
        }
    }
    return out;
}
bool Map::within(const Uuid& inner, const Uuid& outer) const {
    Uuid at = inner;
    for (std::size_t guard = 0; guard <= m_ideas.size() && !at.empty(); ++guard) {
        if (at == outer) return true;
        const Idea* i = idea(at);
        if (!i) return false;
        at = i->container;
    }
    return false;
}
std::optional<Vec3> Map::pin(const ViewId& v, const Uuid& id) const {
    const auto vit = m_pins.find(v);
    if (vit == m_pins.end()) return std::nullopt;
    const auto it = vit->second.find(id);
    if (it == vit->second.end()) return std::nullopt;
    return it->second;
}
std::vector<std::pair<Uuid, Vec3>> Map::pins(const ViewId& v) const {
    std::vector<std::pair<Uuid, Vec3>> out;
    if (auto vit = m_pins.find(v); vit != m_pins.end())
        for (const auto& [id, at] : vit->second) out.emplace_back(id, at);
    return out;
}
std::vector<ViewId> Map::pinned_views() const {
    std::vector<ViewId> out;
    for (const auto& [v, p] : m_pins) if (!p.empty()) out.push_back(v);
    return out;
}
const ViewState& Map::view(const ViewId& v) const {
    static const ViewState kNone{};
    const auto it = m_views.find(v);
    return it == m_views.end() ? kNone : it->second;
}

// ── integrity ───────────────────────────────────────────────────────────────

std::string Map::validate() const {
    for (const auto& [id, i] : m_ideas) {
        if (i.id != id) return "idea key/id mismatch: " + id;
        if (!shape_fits(i.kind, i.shape))
            return "idea " + id + ": shape " + std::string(shape_name(i.shape)) +
                   " does not fit kind " + std::string(kind_name(i.kind));
        if (!i.container.empty()) {
            const Idea* c = idea(i.container);
            if (!c) return "idea " + id + ": container " + i.container + " is missing";
            if (c->kind != Kind::Container) return "idea " + id + ": container " + i.container + " is not a container";
            // Walk up: must reach the top without coming back to `id`.
            Uuid at = i.container;
            for (std::size_t n = 0; !at.empty(); ++n) {
                if (at == id || n > m_ideas.size()) return "idea " + id + ": container cycle";
                const Idea* up = idea(at);
                at = up ? up->container : Uuid{};
            }
        }
    }
    std::set<std::pair<Uuid, Uuid>> pairs;
    for (const auto& [id, t] : m_threads) {
        if (t.id != id) return "thread key/id mismatch: " + id;
        if (t.a == t.b) return "thread " + id + ": joins an idea to itself";
        if (!idea(t.a) || !idea(t.b)) return "thread " + id + ": an end is missing";
        if (!(t.weight >= kMinWeight && t.weight <= kMaxWeight)) return "thread " + id + ": weight out of range";
        if (!pairs.insert(std::minmax(t.a, t.b)).second) return "thread " + id + ": second thread for one pair";
    }
    for (const auto& [v, ps] : m_pins)
        for (const auto& [id, at] : ps)
            if (!idea(id)) return "pin " + v + "|" + id + ": idea is missing";
    if (!m_focus.empty() && !idea(m_focus)) return "focus " + m_focus + " is missing";
    return {};
}

void Map::reset() {
    m_ideas.clear();
    m_threads.clear();
    m_pins.clear();
    m_title.clear();
    m_views.clear();
    m_focus.clear();
    m_meta = {};
    m_next_order = 1;
}

}  // namespace noodle::model
