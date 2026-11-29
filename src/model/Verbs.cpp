#include "model/Verbs.hpp"

#include "model/Hops.hpp"

#include <algorithm>
#include <set>

namespace noodle::model::verbs {

namespace {
// “Title” -- the step names what it was about (menus: Undo Delete “Plot”).
std::string quoted(const Map& m, const Uuid& id) {
    const Idea* i = m.idea(id);
    return "“" + (i && !i->title.empty() ? i->title : std::string("Untitled")) + "”";
}
std::string count_label(const std::string& verb, const Map& m, const std::vector<Uuid>& ids) {
    if (ids.size() == 1) return verb + " " + quoted(m, ids[0]);
    return verb + " " + std::to_string(ids.size()) + " ideas";
}

// Edit one idea's record through the door. `f` changes a copy; false refuses.
template <class F>
bool edit_idea(MapJournal& j, Map& m, const Uuid& id, const std::string& label, F&& f,
               const std::string& merge_key = {}) {
    const Idea* cur = m.idea(id);
    if (!cur) return false;
    Idea v = *cur;
    if (!f(v)) return false;
    return j.run(label, {key::idea(id)}, [&] { m.put(key::idea(id), Record{v}); }, merge_key);
}

std::vector<Uuid> existing(const Map& m, const std::vector<Uuid>& ids) {
    std::vector<Uuid> out;
    std::set<Uuid> seen;
    for (const auto& id : ids) if (m.idea(id) && seen.insert(id).second) out.push_back(id);
    return out;
}
}  // namespace

// ── ideas ───────────────────────────────────────────────────────────────────

Uuid add_idea(MapJournal& j, Map& m, const NewIdea& n) {
    const Idea* from = n.from.empty() ? nullptr : m.idea(n.from);
    if (!n.from.empty() && !from) return {};
    Uuid container;
    if (n.container) container = *n.container;
    else if (from) container = from->kind == Kind::Container ? from->id : from->container;
    if (!container.empty()) {
        const Idea* c = m.idea(container);
        if (!c || c->kind != Kind::Container) return {};
    }

    Idea idea;
    idea.id        = m.ids().next();
    idea.kind      = n.kind ? *n.kind : guess_kind(m, n.from);
    idea.kind_auto = !n.kind.has_value();
    idea.shape     = n.shape ? fit_shape(idea.kind, *n.shape) : default_shape(idea.kind);
    idea.title     = n.title;
    idea.container = container;
    idea.order     = m.next_order();

    std::optional<Thread> thread;
    // A new idea INSIDE the container it was made off is a member, not an
    // associate: membership is the link (R3.3), so no thread.
    if (from && from->id != container) {
        Thread t;
        t.id     = m.ids().next();
        t.a      = from->id;
        t.b      = idea.id;
        t.weight = std::clamp(n.weight, kMinWeight, kMaxWeight);
        t.order  = m.next_order();
        thread   = t;
    }

    j.run("Add “" + (n.title.empty() ? std::string("Untitled") : n.title) + "”", {}, [&] {
        std::vector<Map::Id> made{key::idea(idea.id)};
        m.put(made.back(), Record{idea});
        if (thread) {
            made.push_back(key::thread(thread->id));
            m.put(made.back(), Record{*thread});
        }
        if (n.at && !n.view.empty()) {
            made.push_back(key::pin(n.view, idea.id));
            m.put(made.back(), Record{Pin{*n.at}});
        }
        return made;
    });
    return idea.id;
}

bool delete_ideas(MapJournal& j, Map& m, const std::vector<Uuid>& want) {
    const auto ids = existing(m, want);
    if (ids.empty()) return false;
    const std::set<Uuid> doomed(ids.begin(), ids.end());

    std::vector<Map::Id> keys;
    for (const auto& id : ids) keys.push_back(key::idea(id));
    std::set<Uuid> threads;
    for (const auto& id : ids)
        for (auto* t : m.threads_of(id)) threads.insert(t->id);
    for (const auto& t : threads) keys.push_back(key::thread(t));
    for (const auto& v : m.pinned_views())
        for (const auto& id : ids)
            if (m.pin(v, id)) keys.push_back(key::pin(v, id));

    // Members of a doomed container move up to the nearest surviving ancestor.
    std::vector<std::pair<Uuid, Uuid>> rehome;   // member, new container
    for (auto* i : m.ideas()) {
        if (doomed.contains(i->id) || !doomed.contains(i->container)) continue;
        Uuid up = i->container;
        while (!up.empty() && doomed.contains(up)) {
            const Idea* c = m.idea(up);
            up = c ? c->container : Uuid{};
        }
        rehome.emplace_back(i->id, up);
        keys.push_back(key::idea(i->id));
    }

    const std::string label = count_label("Delete", m, ids);
    const bool kept = j.run(label, keys, [&] {
        for (const auto& [id, up] : rehome) {
            Idea v = *m.idea(id);
            v.container = up;
            m.put(key::idea(id), Record{v});
        }
        for (const auto& k : keys) {
            if (k[0] == 'i' && !doomed.contains(k.substr(2))) continue;   // a re-homed member
            m.put(k, std::nullopt);
        }
    });
    if (doomed.contains(m.focus())) m.set_focus({});   // navigation, not a step
    return kept;
}

bool set_title(MapJournal& j, Map& m, const Uuid& id, const std::string& text) {
    return edit_idea(j, m, id, "Rename " + quoted(m, id),
                     [&](Idea& v) { v.title = text; return true; }, "title:" + id);
}

bool set_notes(MapJournal& j, Map& m, const Uuid& id, const std::string& text) {
    return edit_idea(j, m, id, "Notes of " + quoted(m, id),
                     [&](Idea& v) { v.notes = text; return true; }, "notes:" + id);
}

bool set_kind(MapJournal& j, Map& m, const Uuid& id, Kind k) {
    const Idea* cur = m.idea(id);
    if (!cur) return false;
    if (cur->kind == Kind::Container && k != Kind::Container && !m.members(id).empty()) return false;
    return edit_idea(j, m, id, "Kind of " + quoted(m, id), [&](Idea& v) {
        v.kind      = k;
        v.kind_auto = false;
        v.shape     = fit_shape(k, v.shape);
        return true;
    });
}

bool set_shape(MapJournal& j, Map& m, const Uuid& id, Shape s) {
    return edit_idea(j, m, id, "Shape of " + quoted(m, id), [&](Idea& v) {
        if (!shape_fits(v.kind, s)) return false;
        v.shape = s;
        return true;
    });
}

bool set_colour(MapJournal& j, Map& m, const Uuid& id, std::optional<Colour> c) {
    return edit_idea(j, m, id, "Colour of " + quoted(m, id),
                     [&](Idea& v) { v.colour = c; return true; }, "colour:" + id);
}

bool set_image(MapJournal& j, Map& m, const Uuid& id, std::optional<ImageRef> img) {
    return edit_idea(j, m, id, (img ? "Image for " : "Remove image from ") + quoted(m, id),
                     [&](Idea& v) { v.image = img; return true; });
}

bool move_into(MapJournal& j, Map& m, const std::vector<Uuid>& want, const Uuid& container) {
    if (!container.empty()) {
        const Idea* c = m.idea(container);
        if (!c || c->kind != Kind::Container) return false;
    }
    const auto ids = existing(m, want);
    if (ids.empty()) return false;
    for (const auto& id : ids)
        if (!container.empty() && m.within(container, id)) return false;   // into itself
    std::vector<Map::Id> keys;
    for (const auto& id : ids) keys.push_back(key::idea(id));
    const std::string where = container.empty() ? std::string("top level") : quoted(m, container);
    return j.run(count_label("Move", m, ids) + " into " + where, keys, [&] {
        for (const auto& id : ids) {
            Idea v = *m.idea(id);
            v.container = container;
            m.put(key::idea(id), Record{v});
        }
    });
}

// ── threads ─────────────────────────────────────────────────────────────────

Uuid add_thread(MapJournal& j, Map& m, const Uuid& a, const Uuid& b, double weight) {
    if (a == b || !m.idea(a) || !m.idea(b) || m.thread_between(a, b)) return {};
    Thread t;
    t.id     = m.ids().next();
    t.a      = a;
    t.b      = b;
    t.weight = std::clamp(weight, kMinWeight, kMaxWeight);
    t.order  = m.next_order();
    j.run("Thread " + quoted(m, a) + " to " + quoted(m, b), {}, [&] {
        m.put(key::thread(t.id), Record{t});
        return std::vector<Map::Id>{key::thread(t.id)};
    });
    return t.id;
}

bool delete_thread(MapJournal& j, Map& m, const Uuid& id) {
    const Thread* t = m.thread(id);
    if (!t) return false;
    return j.run("Delete thread " + quoted(m, t->a) + " to " + quoted(m, t->b), {key::thread(id)},
                 [&] { m.put(key::thread(id), std::nullopt); });
}

bool set_weight(MapJournal& j, Map& m, const Uuid& id, double w) {
    const Thread* cur = m.thread(id);
    if (!cur || !(w == w)) return false;   // NaN refused
    Thread v = *cur;
    v.weight = std::clamp(w, kMinWeight, kMaxWeight);
    return j.run("Weight of thread", {key::thread(id)},
                 [&] { m.put(key::thread(id), Record{v}); }, "weight:" + id);
}

// ── positions ───────────────────────────────────────────────────────────────

bool pin(MapJournal& j, Map& m, const ViewId& v, const Uuid& id, Vec3 at) {
    if (!m.idea(id) || v.empty()) return false;
    return j.run("Move " + quoted(m, id), {key::pin(v, id)},
                 [&] { m.put(key::pin(v, id), Record{Pin{at}}); }, "pin:" + v + "|" + id);
}

bool unpin(MapJournal& j, Map& m, const ViewId& v, const std::vector<Uuid>& ids) {
    std::vector<Map::Id> keys;
    for (const auto& id : ids) if (m.pin(v, id)) keys.push_back(key::pin(v, id));
    if (keys.empty()) return false;
    return j.run("Release position", keys, [&] { for (const auto& k : keys) m.put(k, std::nullopt); });
}

void drag_begin(MapJournal& j, Map& m, const ViewId& v, const std::vector<Uuid>& want) {
    const auto ids = existing(m, want);
    if (ids.empty() || v.empty()) return;
    std::vector<Map::Id> keys;
    for (const auto& id : ids) keys.push_back(key::pin(v, id));
    j.begin(count_label("Move", m, ids), keys);
}

void drag_to(MapJournal& j, Map& m, const ViewId& v, const Uuid& id, Vec3 at) {
    if (!m.idea(id) || v.empty()) return;
    // Through the door even mid-drag: inside the open gesture this just writes.
    j.run("Move " + quoted(m, id), {key::pin(v, id)},
          [&] { m.put(key::pin(v, id), Record{Pin{at}}); });
}

bool drag_end(MapJournal& j) { return j.commit(); }

bool tidy(MapJournal& j, Map& m, const ViewId& v) {
    std::vector<Map::Id> keys;
    for (const auto& [id, at] : m.pins(v)) keys.push_back(key::pin(v, id));
    if (keys.empty()) return false;
    return j.run("Tidy", keys, [&] { for (const auto& k : keys) m.put(k, std::nullopt); });
}

// ── the map ─────────────────────────────────────────────────────────────────

bool rename_map(MapJournal& j, Map& m, const std::string& title) {
    return j.run("Rename map", {key::title()}, [&] {
        m.put(key::title(), title.empty() ? std::nullopt : std::optional<Record>{MapTitle{title}});
    }, "map-title");
}

// ── the table ───────────────────────────────────────────────────────────────

const std::vector<Verb>& table() {
    using F = Fixture;
    static const std::vector<Verb> t = {
        {"add_idea",       [](MapJournal& j, Map& m, const F&)  { add_idea(j, m, {.title = "Loose"}); }},
        {"add_idea_from",  [](MapJournal& j, Map& m, const F& f) { add_idea(j, m, {.title = "Child", .from = f.ids[1]}); }},
        {"add_idea_shaped", [](MapJournal& j, Map& m, const F&) {
             add_idea(j, m, {.title = "Cloudy", .kind = Kind::Part, .shape = Shape::Cloud,
                             .view = views::kCanvas, .at = Vec3{3, 4, 0}}); }},
        {"add_idea_in",    [](MapJournal& j, Map& m, const F& f) { add_idea(j, m, {.title = "Inside", .from = f.ids[3]}); }},
        {"delete_idea",    [](MapJournal& j, Map& m, const F& f) { delete_ideas(j, m, {f.ids[1]}); }},
        {"delete_container", [](MapJournal& j, Map& m, const F& f) { delete_ideas(j, m, {f.ids[3]}); }},
        {"delete_many",    [](MapJournal& j, Map& m, const F& f) { delete_ideas(j, m, {f.ids[0], f.ids[4]}); }},
        {"set_title",      [](MapJournal& j, Map& m, const F& f) { set_title(j, m, f.ids[1], "Renamed"); }},
        {"set_notes",      [](MapJournal& j, Map& m, const F& f) { set_notes(j, m, f.ids[1], "Some notes\nline two"); }},
        {"set_kind",       [](MapJournal& j, Map& m, const F& f) { set_kind(j, m, f.ids[2], Kind::Container); }},
        {"set_shape",      [](MapJournal& j, Map& m, const F& f) { set_shape(j, m, f.ids[1], Shape::Cloud); }},
        {"set_colour",     [](MapJournal& j, Map& m, const F& f) { set_colour(j, m, f.ids[1], Colour{200, 40, 40, 255}); }},
        {"set_image",      [](MapJournal& j, Map& m, const F& f) { set_image(j, m, f.ids[1], ImageRef{"images/x.png"}); }},
        {"move_into",      [](MapJournal& j, Map& m, const F& f) { move_into(j, m, {f.ids[1], f.ids[2]}, f.ids[3]); }},
        {"move_out",       [](MapJournal& j, Map& m, const F& f) { move_into(j, m, {f.ids[4]}, {}); }},
        {"add_thread",     [](MapJournal& j, Map& m, const F& f) { add_thread(j, m, f.ids[2], f.ids[3], 2); }},
        {"delete_thread",  [](MapJournal& j, Map& m, const F& f) { delete_thread(j, m, f.threads[0]); }},
        {"set_weight",     [](MapJournal& j, Map& m, const F& f) { set_weight(j, m, f.threads[1], 3); }},
        {"pin",            [](MapJournal& j, Map& m, const F& f) { pin(j, m, views::kCanvas, f.ids[2], {4, 5, 0}); }},
        {"unpin",          [](MapJournal& j, Map& m, const F& f) { unpin(j, m, views::kSphere, {f.ids[1]}); }},
        {"drag",           [](MapJournal& j, Map& m, const F& f) {
             drag_begin(j, m, views::kSphere, {f.ids[1], f.ids[2]});
             drag_to(j, m, views::kSphere, f.ids[1], {1, 1, 1});
             drag_to(j, m, views::kSphere, f.ids[2], {2, 2, 2});
             drag_to(j, m, views::kSphere, f.ids[1], {3, 3, 3});
             drag_end(j); }},
        // s003 (M2): the canvas's own gestures.
        {"add_idea_at",    [](MapJournal& j, Map& m, const F& f) {
             add_idea(j, m, {.title = "Here", .from = f.ids[1], .view = views::kCanvas, .at = Vec3{40, 50, 0}}); }},
        {"drag_into",      [](MapJournal& j, Map& m, const F& f) {   // a drag that drops into a container
             drag_begin(j, m, views::kCanvas, {f.ids[2]});
             drag_to(j, m, views::kCanvas, f.ids[2], {300, 200, 0});
             move_into(j, m, {f.ids[2]}, f.ids[3]);
             drag_end(j); }},
        {"tidy",           [](MapJournal& j, Map& m, const F&)  { tidy(j, m, views::kSphere); }},
        {"rename_map",     [](MapJournal& j, Map& m, const F&)  { rename_map(j, m, "Novel"); }},
    };
    return t;
}

}  // namespace noodle::model::verbs
