#pragma once
// model::Map -- the whole map, and the ONE store the undo journal writes.
// GTK-free; linked into noodle_selftest and exercised there.
//
// ── one store, many record types ───────────────────────────────────────────
// core::Journal wants ONE store with ONE Id and ONE Value type. A map has
// ideas, threads, per-view pins and a title, so:
//   Id    = a string key with a type prefix:   "i:<uuid>"  an idea
//                                               "t:<uuid>"  a thread
//                                               "p:<view>|<uuid>"  a pin
//                                               "m:title"   the map's title
//   Value = std::variant<Idea, Thread, Pin, MapTitle>
// The key says which alternative the value holds; put() refuses a mismatch.
// A step that deletes an idea and its threads and its pins is therefore still
// one step of plain (key, before, after) pictures -- no per-verb inverse.
//
// ── what is NOT in the store (and so is not undoable) ──────────────────────
// R9.1: camera moves are not steps. Same for the focus (R4.5: a focus change is
// navigation -- a wormhole jump -- not an edit) and a view's filter (R5.1: it
// changes what you see, not what the map says). These live on the Map as plain
// fields with plain setters. They are saved, but Ctrl+Z never walks them.
//
// ── the record's place is in the value ─────────────────────────────────────
// An idea's container and creation `order` are fields of the Idea, so putting
// an old Idea back puts it back in its container and its slot.
#include "core/Undo.hpp"
#include "model/Types.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <variant>
#include <vector>

namespace noodle::model {

struct Pin {
    Vec3 at;
    bool operator==(const Pin&) const = default;
};
struct MapTitle {
    std::string text;
    bool operator==(const MapTitle&) const = default;
};

using Record = std::variant<Idea, Thread, Pin, MapTitle>;

namespace key {
inline std::string idea(const Uuid& id)   { return "i:" + id; }
inline std::string thread(const Uuid& id) { return "t:" + id; }
inline std::string pin(const ViewId& v, const Uuid& id) { return "p:" + v + "|" + id; }
inline std::string title() { return "m:title"; }
}  // namespace key

// Per-view state. `pins` ARE undoable and live in the store; this struct holds
// only the non-undoable part, beside them.
struct ViewState {
    Camera camera;
    Filter filter;
    bool operator==(const ViewState&) const = default;
};

// Uuid source. Random by default; seed() makes it deterministic (the selftest
// pins ids so it can name them).
class Ids {
public:
    Ids();
    void seed(std::uint64_t s) { m_rng.seed(s); }
    Uuid next();
    static bool valid(const std::string& s);   // lowercase 8-4-4-4-12 hex, version 4
private:
    std::mt19937_64 m_rng;
};

class Map {
public:
    using Id    = std::string;
    using Value = Record;

    // ── the journal's contract ──────────────────────────────────────────────
    std::optional<Record> get(const Id& k) const;
    void put(const Id& k, const std::optional<Record>& v);

    // ── reading ─────────────────────────────────────────────────────────────
    const Idea*   idea(const Uuid& id) const;
    const Thread* thread(const Uuid& id) const;
    std::vector<const Idea*>   ideas() const;     // creation order
    std::vector<const Thread*> threads() const;   // creation order
    std::vector<const Thread*> threads_of(const Uuid& idea) const;
    const Thread* thread_between(const Uuid& a, const Uuid& b) const;
    std::vector<Uuid> neighbours(const Uuid& idea) const;
    std::vector<const Idea*> members(const Uuid& container) const;   // direct; "" = top level
    // Every idea nested under `container`, any depth (not the container itself).
    std::vector<Uuid> descendants(const Uuid& container) const;
    // True if `inner` is `outer` or sits anywhere inside it.
    bool within(const Uuid& inner, const Uuid& outer) const;
    std::optional<Vec3> pin(const ViewId& v, const Uuid& id) const;
    std::vector<std::pair<Uuid, Vec3>> pins(const ViewId& v) const;   // sorted by uuid
    std::vector<ViewId> pinned_views() const;                         // views with any pin
    const std::string& title() const { return m_title; }
    std::size_t idea_count() const { return m_ideas.size(); }
    std::size_t thread_count() const { return m_threads.size(); }
    bool empty() const { return m_ideas.empty() && m_threads.empty() && m_pins.empty() && m_title.empty(); }

    // ── not undoable: navigation and per-view look ──────────────────────────
    const Uuid& focus() const { return m_focus; }
    void set_focus(const Uuid& id) { m_focus = id; }   // "" or an existing idea; validate() checks
    const ViewState& view(const ViewId& v) const;
    ViewState& view_mut(const ViewId& v) { return m_views[v]; }
    const std::map<ViewId, ViewState>& views() const { return m_views; }
    Meta& meta() { return m_meta; }
    const Meta& meta() const { return m_meta; }

    // ── ids and order ───────────────────────────────────────────────────────
    Ids& ids() { return m_ids; }
    std::int64_t next_order() { return m_next_order++; }

    // ── integrity: "" if the map is well-formed, else the first problem ─────
    // Threads join two existing, different ideas; one thread per pair; weights
    // in range; containers exist, are Containers, and never contain themselves;
    // shapes fit kinds; pins name existing ideas; focus is "" or an idea.
    std::string validate() const;

    // ── the one-door guard (docs/undo.md) ───────────────────────────────────
    void set_door(std::function<bool()> open) { m_door = std::move(open); }
    int  strays() const { return m_strays; }
    int  refused() const { return m_refused; }   // puts whose value did not match the key
    struct Loading {   // a load is not a user choice: say so, by scope
        explicit Loading(Map& m) : m_m(m) { ++m_m.m_loading; }
        ~Loading() { --m_m.m_loading; }
        Loading(const Loading&) = delete;
        Loading& operator=(const Loading&) = delete;
        Map& m_m;
    };
    // Called after every put (the UI queues a repaint here).
    void set_on_change(std::function<void()> f) { m_changed = std::move(f); }

    // Forget everything (a new document). Not a step: the caller clears the journal.
    void reset();

private:
    std::map<Uuid, Idea>                    m_ideas;
    std::map<Uuid, Thread>                  m_threads;
    std::map<ViewId, std::map<Uuid, Vec3>>  m_pins;
    std::string                             m_title;
    std::map<ViewId, ViewState>             m_views;
    Uuid                                    m_focus;
    Meta                                    m_meta;
    Ids                                     m_ids;
    std::int64_t                            m_next_order = 1;
    int                                     m_strays = 0, m_refused = 0, m_loading = 0;
    std::function<bool()>                   m_door;
    std::function<void()>                   m_changed;
};

using MapJournal = core::Journal<Map>;

}  // namespace noodle::model
