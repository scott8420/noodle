#pragma once
// model::verbs -- every user choice that changes a map. Each one goes through
// the journal's ONE DOOR (Journal::run, or a gesture) and is listed in
// verbs(), which the selftest walks: one door, undo restores exactly, redo
// re-applies exactly, the map stays valid. A verb the UI offers and the table
// lacks is the gap the gate cannot see -- add it here in the same change that
// adds its button (RULES: "Undo from the first write").
//
// Refusals return false / "" and record NO step: a delete of nothing, a thread
// to itself, a container moved into itself. The UI greys what it can; the
// verb is the last word.
//
// Not here, on purpose (R9.1 / ARCHITECTURE "Undo"): focus, camera, filter,
// zoom-into, hover, selection. They are Map setters, outside the door.
#include "model/Map.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace noodle::model::verbs {

// ── ideas ───────────────────────────────────────────────────────────────────
struct NewIdea {
    std::string         title{};
    Uuid                from{};      // made off this idea: a thread joins them (R1.6)
    std::optional<Uuid> container{}; // nullopt: from's container (or `from` itself if
                                     // it is a Container), else the top level
    std::optional<Kind> kind{};      // nullopt: guess_kind(from)
    // s005: the toolbar's shape tools. nullopt: the kind's default shape; a
    // shape that does not fit the kind is mapped across (fit_shape).
    std::optional<Shape> shape{};
    double              weight = 1;  // the joining thread's weight
    // s003: where it lands. With both set, the idea is pinned at `at` in
    // `view` IN THE SAME STEP (a double-click on the canvas is one undo).
    ViewId              view{};
    std::optional<Vec3> at{};
};
// Returns the new idea's id ("" if refused: `from` or `container` missing,
// container not a Container). One step: the idea AND its thread.
Uuid add_idea(MapJournal& j, Map& m, const NewIdea& n);

// Delete ideas, with every thread touching them and every pin of them in every
// view. A deleted container's members move up to its container (they are not
// deleted with it). One step. If the focus goes, the focus becomes "".
bool delete_ideas(MapJournal& j, Map& m, const std::vector<Uuid>& ids);

// Typing folds into one step per field per idea (merge window, 1500 ms).
bool set_title(MapJournal& j, Map& m, const Uuid& id, const std::string& text);
bool set_notes(MapJournal& j, Map& m, const Uuid& id, const std::string& text);
// The dropdown override (R1.6): kind_auto becomes false, shape follows the
// kind's family. Refused: leaving Container while it still has members.
bool set_kind(MapJournal& j, Map& m, const Uuid& id, Kind k);
bool set_shape(MapJournal& j, Map& m, const Uuid& id, Shape s);   // refused if it does not fit
bool set_colour(MapJournal& j, Map& m, const Uuid& id, std::optional<Colour> c);
// The image reference only. Copying the file into the bundle is io::Bundle's
// job (import_image) and happens first; undo leaves the copied file in place.
bool set_image(MapJournal& j, Map& m, const Uuid& id, std::optional<ImageRef> img);
// R3.3: one field write per idea. `container` "" = top level. Refused if the
// target is not a Container or any idea would end up inside itself.
bool move_into(MapJournal& j, Map& m, const std::vector<Uuid>& ids, const Uuid& container);

// ── threads ─────────────────────────────────────────────────────────────────
// Returns the new thread's id; "" if refused (missing end, a == b, the pair
// already joined -- one thread per pair; change its weight instead).
Uuid add_thread(MapJournal& j, Map& m, const Uuid& a, const Uuid& b, double weight = 1);
bool delete_thread(MapJournal& j, Map& m, const Uuid& id);
// Clamped to [kMinWeight, kMaxWeight]. Key repeats fold into one step.
bool set_weight(MapJournal& j, Map& m, const Uuid& id, double w);

// ── positions (R5.2 / R5.3) ─────────────────────────────────────────────────
// A hand position in ONE view. Other views never change.
bool pin(MapJournal& j, Map& m, const ViewId& v, const Uuid& id, Vec3 at);
bool unpin(MapJournal& j, Map& m, const ViewId& v, const std::vector<Uuid>& ids);
// A drag of one or more ideas = ONE step: begin at press, to() per motion,
// end at release (cancel on Escape: Journal::cancel()).
void drag_begin(MapJournal& j, Map& m, const ViewId& v, const std::vector<Uuid>& ids);
void drag_to(MapJournal& j, Map& m, const ViewId& v, const Uuid& id, Vec3 at);
bool drag_end(MapJournal& j);
// Tidy = forget the current view's hand positions (the layout re-places them).
// One step; other views are untouched. M3's layout gives it the animation.
bool tidy(MapJournal& j, Map& m, const ViewId& v);

// ── the map ─────────────────────────────────────────────────────────────────
bool rename_map(MapJournal& j, Map& m, const std::string& title);

// ── the verb table the selftest walks ───────────────────────────────────────
// Each runs on the selftest's fixture (selftest_model.cpp builds it):
// ids[0] a Core, ids[1], ids[2] Parts, ids[3] a Container holding ids[4];
// threads t[0] = ids[0]-ids[1], t[1] = ids[0]-ids[2], t[2] = ids[1]-ids[4];
// a sphere pin on ids[1].
struct Fixture {
    std::vector<Uuid> ids;
    std::vector<Uuid> threads;
};
struct Verb {
    std::string name;
    std::function<void(MapJournal&, Map&, const Fixture&)> run;
};
const std::vector<Verb>& table();

}  // namespace noodle::model::verbs
