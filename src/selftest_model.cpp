// selftest_model -- M1: the model, exercised headless (RULES: "model/ is
// GTK-free and selftested"). Called from noodle_selftest's main().
//
//   * Ids        -- v4 format, unique, seedable;
//   * the GATE   -- every verb in verbs::table(): one door (no strays), one
//                   step, the map valid after, undo puts it back exactly, redo
//                   reproduces it exactly;
//   * refusals   -- no step, nothing written;
//   * kind guess, hops, computed parents (the Colour example from s001);
//   * gestures, merging, Tidy's one-view rule, container delete re-homing;
//   * JSON       -- round-trip byte-stable, user text exact, every refusal;
//   * Bundle     -- the folder, images copied in and across, missing reported.

#include "model/CanvasGeom.hpp"
#include "model/Hops.hpp"
#include "model/Map.hpp"
#include "model/Verbs.hpp"
#include "model/io/Bundle.hpp"
#include "model/io/Json.hpp"

#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <set>
#include <string>

namespace m  = noodle::model;
namespace vb = noodle::model::verbs;
namespace fs = std::filesystem;

using Check = std::function<void(const std::string&, bool, const std::string&)>;

namespace {

// A map + its journal, wired the way the Shell wires them (the door).
struct Doc {
    m::Map        map;
    m::MapJournal j{map};
    Doc() {
        map.ids().seed(42);
        map.set_door([this] { return j.open(); });
    }
};

// The verb table's fixture (see verbs::Fixture): built THROUGH the verbs, then
// the journal is cleared so each verb's step stands alone.
vb::Fixture build(Doc& d) {
    vb::Fixture f;
    f.ids.push_back(vb::add_idea(d.j, d.map, {.title = "Core"}));
    f.ids.push_back(vb::add_idea(d.j, d.map, {.title = "Red", .from = f.ids[0]}));
    f.ids.push_back(vb::add_idea(d.j, d.map, {.title = "Green", .from = f.ids[0]}));
    f.ids.push_back(vb::add_idea(d.j, d.map, {.title = "Box", .kind = m::Kind::Container}));
    f.ids.push_back(vb::add_idea(d.j, d.map, {.title = "Member", .container = f.ids[3]}));
    for (auto* t : d.map.threads()) f.threads.push_back(t->id);
    f.threads.push_back(vb::add_thread(d.j, d.map, f.ids[1], f.ids[4]));
    vb::pin(d.j, d.map, m::views::kSphere, f.ids[1], {1, 2, 3});
    d.j.clear();
    return f;
}

std::string snap(const m::Map& map) { return m::io::to_json(map); }

std::string tmpdir(const std::string& name) {
    const fs::path p = fs::temp_directory_path() / ("noodle_selftest_" + name);
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p.string();
}

}  // namespace

void model_selftest(const Check& check) {
    // ── Ids ─────────────────────────────────────────────────────────────────
    std::cout << "\n-- model: ids --\n";
    {
        m::Ids a, b, c;
        a.seed(7); b.seed(7);
        const auto x = a.next();
        check("ids: v4 format", m::Ids::valid(x), x);
        check("ids: seeded = deterministic", x == b.next(), "");
        std::set<std::string> seen;
        bool ok = true;
        for (int i = 0; i < 2000; ++i) ok = ok && m::Ids::valid(c.next()) && seen.insert(c.next()).second;
        check("ids: 2000 unique, all valid", ok, "");
        check("ids: rejects junk", !m::Ids::valid("") && !m::Ids::valid("not-a-uuid") &&
              !m::Ids::valid("A0000000-0000-4000-8000-000000000000") &&
              !m::Ids::valid("00000000-0000-1000-8000-000000000000"), "");
    }

    // ── the fixture itself ──────────────────────────────────────────────────
    std::cout << "\n-- model: fixture --\n";
    {
        Doc d;
        const auto f = build(d);
        check("fixture: 5 ideas, 3 threads, valid, no strays",
              d.map.idea_count() == 5 && d.map.thread_count() == 3 && d.map.validate().empty() &&
              d.map.strays() == 0 && d.map.refused() == 0, d.map.validate());
        check("fixture: member inside the box, no thread to it from the box",
              d.map.idea(f.ids[4])->container == f.ids[3] && !d.map.thread_between(f.ids[3], f.ids[4]), "");
    }

    // ── THE GATE: every verb ────────────────────────────────────────────────
    std::cout << "\n-- model: verb gate --\n";
    for (const auto& v : vb::table()) {
        Doc d;
        const auto f = build(d);
        const std::string before = snap(d.map);
        v.run(d.j, d.map, f);
        const std::string after = snap(d.map);
        check("gate: " + v.name + " changes the map", before != after, "");
        check("gate: " + v.name + " goes through the door", d.map.strays() == 0 && d.map.refused() == 0,
              std::to_string(d.map.strays()) + " strays");
        check("gate: " + v.name + " is ONE step", d.j.size() == 1, std::to_string(d.j.size()));
        check("gate: " + v.name + " leaves the map valid", d.map.validate().empty(), d.map.validate());
        d.j.undo();
        check("gate: " + v.name + " undo restores exactly", snap(d.map) == before, "");
        check("gate: " + v.name + " valid after undo", d.map.validate().empty(), d.map.validate());
        d.j.redo();
        check("gate: " + v.name + " redo reproduces exactly", snap(d.map) == after, "");
        check("gate: " + v.name + " no strays through undo/redo", d.map.strays() == 0, "");
    }

    // ── refusals: no step, nothing written ──────────────────────────────────
    std::cout << "\n-- model: refusals --\n";
    {
        Doc d;
        const auto f = build(d);
        const std::string before = snap(d.map);
        const bool any =
            !vb::add_thread(d.j, d.map, f.ids[1], f.ids[1]).empty() ||          // to itself
            !vb::add_thread(d.j, d.map, f.ids[1], f.ids[0]).empty() ||          // pair already joined (reversed)
            !vb::add_thread(d.j, d.map, f.ids[1], "nope").empty() ||
            vb::move_into(d.j, d.map, {f.ids[3]}, f.ids[3]) ||                  // into itself
            vb::move_into(d.j, d.map, {f.ids[1]}, f.ids[2]) ||                  // not a container
            vb::set_kind(d.j, d.map, f.ids[3], m::Kind::Part) ||                // container with members
            vb::set_shape(d.j, d.map, f.ids[1], m::Shape::Box) ||               // container shape on a part
            vb::delete_ideas(d.j, d.map, {"nope"}) ||
            vb::delete_thread(d.j, d.map, "nope") ||
            vb::tidy(d.j, d.map, m::views::kCanvas) ||                          // nothing pinned there
            vb::set_title(d.j, d.map, f.ids[1], "Red") ||                       // to itself: no step
            !vb::add_idea(d.j, d.map, {.title = "x", .from = "nope"}).empty() ||
            !vb::add_idea(d.j, d.map, {.title = "x", .container = f.ids[1]}).empty();
        check("refusals: every one says no", !any, "");
        check("refusals: no step, map unchanged", d.j.size() == 0 && snap(d.map) == before, "");
        // Nested: a container into its own member container.
        const auto inner = vb::add_idea(d.j, d.map, {.title = "Inner", .container = f.ids[3],
                                                     .kind = m::Kind::Container});
        check("refusals: container into its own descendant",
              !vb::move_into(d.j, d.map, {f.ids[3]}, inner), "");
        check("refusals: NaN weight", !vb::set_weight(d.j, d.map, f.threads[0], 0.0 / 0.0), "");
        vb::set_weight(d.j, d.map, f.threads[0], 1e9);
        check("weight: clamped to the max", d.map.thread(f.threads[0])->weight == m::kMaxWeight, "");
    }

    // ── kind guess (R1.6) ───────────────────────────────────────────────────
    std::cout << "\n-- model: kind guess --\n";
    {
        Doc d;
        const auto core = vb::add_idea(d.j, d.map, {.title = "Core"});
        const auto part = vb::add_idea(d.j, d.map, {.title = "P", .from = core});
        const auto emb  = vb::add_idea(d.j, d.map, {.title = "E", .from = part});
        const auto emb2 = vb::add_idea(d.j, d.map, {.title = "E2", .from = emb});
        const auto* c = d.map.idea(core);
        check("guess: made off nothing -> Core, globe", c->kind == m::Kind::Core && c->kind_auto &&
              c->shape == m::Shape::Globe, "");
        check("guess: off the core -> Part", d.map.idea(part)->kind == m::Kind::Part, "");
        check("guess: two hops -> Embellishment", d.map.idea(emb)->kind == m::Kind::Embellishment, "");
        check("guess: three hops -> Embellishment", d.map.idea(emb2)->kind == m::Kind::Embellishment, "");
        const auto box  = vb::add_idea(d.j, d.map, {.title = "Box", .kind = m::Kind::Container});
        const auto in   = vb::add_idea(d.j, d.map, {.title = "In", .from = box});
        check("guess: given kind is not auto", !d.map.idea(box)->kind_auto, "");
        check("guess: off a container -> Part, inside it, no thread",
              d.map.idea(in)->kind == m::Kind::Part && d.map.idea(in)->container == box &&
              d.map.threads_of(in).empty(), "");
        // A part with no core in reach acts as the root.
        vb::set_kind(d.j, d.map, core, m::Kind::Part);
        const auto lone = vb::add_idea(d.j, d.map, {.title = "L", .from = part});
        check("guess: no core in reach -> Part", d.map.idea(lone)->kind == m::Kind::Part, "");
        check("override: set_kind clears kind_auto, shape follows", !d.map.idea(core)->kind_auto &&
              d.map.idea(core)->shape == m::Shape::Globe, "");
        vb::set_kind(d.j, d.map, part, m::Kind::Container);
        check("override: Rounded part -> Box container", d.map.idea(part)->shape == m::Shape::Box, "");
        check("override: map still valid", d.map.validate().empty(), d.map.validate());
    }

    // ── hops + computed parents (the s001 Colour example) ───────────────────
    std::cout << "\n-- model: hops --\n";
    {
        Doc d;
        auto add = [&](const char* t, const m::Uuid& from = {}) {
            return vb::add_idea(d.j, d.map, {.title = t, .from = from});
        };
        const auto colour = add("Colour");
        const auto red = add("Red", colour), green = add("Green", colour), blue = add("Blue", colour);
        const auto yellow = add("Yellow", green);
        vb::add_thread(d.j, d.map, red, yellow, 2.0);   // orange = 2 red : 1 yellow -- here, red pulls harder
        const auto island = add("Island");
        const auto h = m::hops_from(d.map, {colour});
        check("hops: core 0, primaries 1, yellow 2", h.at(colour) == 0 && h.at(red) == 1 &&
              h.at(green) == 1 && h.at(blue) == 1 && h.at(yellow) == 2, "");
        check("hops: unreached idea is absent (R4.6)", !h.contains(island), "");
        const auto p = m::parents(d.map, colour, yellow);
        check("parents: yellow has red and green, heavier first",
              p.size() == 2 && p[0] == red && p[1] == green, "");
        check("parents: the focus has none", m::parents(d.map, colour, colour).empty(), "");
        // Refocus on Red: the same threads read differently (R4.5).
        check("refocus: Colour's parent is Red", m::parents(d.map, red, colour) == std::vector<m::Uuid>{red}, "");
        check("refocus: Yellow's parent is Red alone", m::parents(d.map, red, yellow) == std::vector<m::Uuid>{red}, "");
        check("refocus: Blue is two hops out", m::hops_from(d.map, {red}).at(blue) == 2, "");
        check("hops_to_core: yellow is 2", m::hops_to_core(d.map, yellow) == 2, "");
        check("hops_to_core: an island made off nothing is its own core", m::hops_to_core(d.map, island) == 0, "");
    }

    // ── journal behaviour on the map ────────────────────────────────────────
    std::cout << "\n-- model: steps --\n";
    {
        Doc d;
        const auto f = build(d);
        const auto t0 = noodle::model::MapJournal::Clock::now();
        vb::set_title(d.j, d.map, f.ids[1], "R");
        vb::set_title(d.j, d.map, f.ids[1], "Ro");
        vb::set_title(d.j, d.map, f.ids[1], "Ros");
        check("typing: one step per field", d.j.size() == 1, std::to_string(d.j.size()));
        vb::set_title(d.j, d.map, f.ids[2], "G");
        check("typing: another idea is another step", d.j.size() == 2, "");
        d.j.undo(); d.j.undo();
        check("typing: undo goes back to before the first key", d.map.idea(f.ids[1])->title == "Red", "");
        (void)t0;
    }
    {
        Doc d;
        const auto f = build(d);
        vb::drag_begin(d.j, d.map, m::views::kCanvas, {f.ids[1]});
        vb::drag_to(d.j, d.map, m::views::kCanvas, f.ids[1], {9, 9, 0});
        d.j.cancel();
        check("drag: Escape puts it back, no step", !d.map.pin(m::views::kCanvas, f.ids[1]) && d.j.size() == 0, "");
        check("drag: cancel was through the door", d.map.strays() == 0, "");
    }
    {
        Doc d;
        const auto f = build(d);
        vb::pin(d.j, d.map, m::views::kCanvas, f.ids[2], {5, 5, 0});
        vb::pin(d.j, d.map, m::views::kSphere, f.ids[2], {7, 7, 7});
        vb::tidy(d.j, d.map, m::views::kSphere);
        check("tidy: the current view's pins are gone", d.map.pins(m::views::kSphere).empty(), "");
        check("tidy: other views untouched (R5.2)", d.map.pin(m::views::kCanvas, f.ids[2]) == m::Vec3{5, 5, 0}, "");
        check("tidy: one step, named", d.j.undo_label() == "Tidy", d.j.undo_label());
        d.j.undo();
        check("tidy: undo brings both sphere pins back", d.map.pins(m::views::kSphere).size() == 2, "");
    }
    {
        Doc d;
        const auto f = build(d);
        const auto outer = vb::add_idea(d.j, d.map, {.title = "Outer", .kind = m::Kind::Container});
        vb::move_into(d.j, d.map, {f.ids[3]}, outer);
        vb::delete_ideas(d.j, d.map, {f.ids[3]});
        check("delete container: member moves up to the outer container",
              d.map.idea(f.ids[4])->container == outer, "");
        check("delete container: valid", d.map.validate().empty(), d.map.validate());
        d.j.undo();
        check("delete container: undo puts the member back inside",
              d.map.idea(f.ids[3]) && d.map.idea(f.ids[4])->container == f.ids[3], "");
    }
    {
        Doc d;
        const auto f = build(d);
        auto order = [&] { std::string s; for (auto* i : d.map.ideas()) s += i->title + ","; return s; };
        const auto was = order();
        d.map.set_focus(f.ids[1]);
        vb::delete_ideas(d.j, d.map, {f.ids[1]});
        check("delete: label names it", d.j.undo_label() == "Delete “Red”", d.j.undo_label());
        check("delete: its threads and pins go with it",
              d.map.threads_of(f.ids[1]).empty() && d.map.pins(m::views::kSphere).empty() &&
              d.map.thread_count() == 1, "");
        check("delete: the focus is let go (navigation, not a step)", d.map.focus().empty(), "");
        d.j.undo();
        check("delete + undo: same slot, same id", order() == was && d.map.idea(f.ids[1]), order());
        check("delete + undo: threads and pin back", d.map.thread_count() == 3 &&
              d.map.pin(m::views::kSphere, f.ids[1]) == m::Vec3{1, 2, 3}, "");
    }

    // ── JSON ────────────────────────────────────────────────────────────────
    std::cout << "\n-- model: json --\n";
    Doc rich;
    {
        auto& d = rich;
        const auto f = build(d);
        vb::set_title(d.j, d.map, f.ids[1], "Röd \"red\" — 赤 \\ tab\there");
        vb::set_notes(d.j, d.map, f.ids[1], "line one\nline two\r\n  indented  \n");
        vb::set_colour(d.j, d.map, f.ids[2], m::Colour{1, 2, 254, 128});
        vb::set_image(d.j, d.map, f.ids[2], m::ImageRef{"images/" + f.ids[2] + ".png"});
        vb::set_weight(d.j, d.map, f.threads[1], 0.333333333333333314829616256247);
        vb::pin(d.j, d.map, m::views::kCanvas, f.ids[0], {-1.5, 1e-7, 0});
        vb::rename_map(d.j, d.map, "My novel");
        d.map.set_focus(f.ids[0]);
        d.map.view_mut(m::views::kSphere).camera = {{1, 2, 3}, 0.5, -0.25, 42};
        d.map.view_mut(m::views::kSphere).filter.hidden = {m::Kind::Embellishment};
        d.map.meta().created = "2026-11-29T00:00:00Z";

        const std::string one = m::io::to_json(d.map);
        Doc back;
        const auto r = m::io::from_json(back.map, one);
        check("json: loads what it wrote", r.ok, r.error);
        check("json: second generation is byte-identical", m::io::to_json(back.map) == one, "");
        check("json: user text exact (R7.4)", back.map.idea(f.ids[1])->title == d.map.idea(f.ids[1])->title &&
              back.map.idea(f.ids[1])->notes == "line one\nline two\r\n  indented  \n", "");
        check("json: colour, image, weight, pins, title",
              back.map.idea(f.ids[2])->colour == m::Colour{1, 2, 254, 128} &&
              back.map.idea(f.ids[2])->image == d.map.idea(f.ids[2])->image &&
              back.map.thread(f.threads[1])->weight == d.map.thread(f.threads[1])->weight &&
              back.map.pin(m::views::kCanvas, f.ids[0]) == m::Vec3{-1.5, 1e-7, 0} &&
              back.map.title() == "My novel", "");
        check("json: focus, camera, filter (not undoable, still saved)",
              back.map.focus() == f.ids[0] && back.map.view(m::views::kSphere) == d.map.view(m::views::kSphere), "");
        check("json: membership and kind_auto", back.map.idea(f.ids[4])->container == f.ids[3] &&
              !back.map.idea(f.ids[3])->kind_auto && back.map.idea(f.ids[1])->kind_auto, "");
        check("json: load is not a step, no strays", back.j.size() == 0 && back.map.strays() == 0, "");
        check("json: utf-8 written as utf-8, not \\u escapes", one.find("赤") != std::string::npos, "");

        // Refusals: each leaves the map empty, never half-loaded.
        auto refuses = [&](const std::string& what, const std::string& text) {
            Doc x;
            vb::add_idea(x.j, x.map, {.title = "was here"});
            const auto rr = m::io::from_json(x.map, text);
            check("json refuses: " + what, !rr.ok && !rr.error.empty() && x.map.empty(), rr.error);
        };
        const std::string a = "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa", b = "bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb";
        auto mapj = [&](const std::string& ideas, const std::string& threads, const std::string& extra = "") {
            return "{\"format\":\"noodle\",\"version\":1" + extra + ",\"ideas\":[" + ideas + "],\"threads\":[" + threads + "]}";
        };
        const std::string ia = "{\"id\":\"" + a + "\",\"title\":\"A\"}";
        refuses("not JSON", "{ nope");
        refuses("not a Noodle map", "{\"format\":\"scapple\",\"version\":1,\"ideas\":[],\"threads\":[]}");
        refuses("a newer format", "{\"format\":\"noodle\",\"version\":2,\"ideas\":[],\"threads\":[]}");
        refuses("a bad id", mapj("{\"id\":\"x\"}", ""));
        refuses("a duplicate id", mapj(ia + "," + ia, ""));
        refuses("an unknown kind", mapj("{\"id\":\"" + a + "\",\"kind\":\"villain\"}", ""));
        refuses("a shape that does not fit", mapj("{\"id\":\"" + a + "\",\"kind\":\"part\",\"shape\":\"box\"}", ""));
        refuses("a dangling thread end", mapj(ia, "{\"id\":\"" + b + "\",\"a\":\"" + a + "\",\"b\":\"" + b + "\"}"));
        refuses("a zero weight", mapj(ia + ",{\"id\":\"" + b + "\"}",
                "{\"id\":\"cccccccc-cccc-4ccc-8ccc-cccccccccccc\",\"a\":\"" + a + "\",\"b\":\"" + b + "\",\"weight\":0}"));
        refuses("a container cycle", mapj("{\"id\":\"" + a + "\",\"kind\":\"container\",\"shape\":\"box\",\"container\":\"" + b +
                "\"},{\"id\":\"" + b + "\",\"kind\":\"container\",\"shape\":\"box\",\"container\":\"" + a + "\"}", ""));
        refuses("an image outside the bundle", mapj("{\"id\":\"" + a + "\",\"image\":\"../etc/passwd\"}", ""));
        refuses("a missing focus", mapj(ia, "", ",\"focus\":\"" + b + "\""));
        Doc mini;
        check("json: a minimal map loads (defaults fill in)", m::io::from_json(mini.map, mapj(ia, "")).ok &&
              mini.map.idea(a)->kind == m::Kind::Part && mini.map.idea(a)->shape == m::Shape::Rounded, "");
    }

    // ── Bundle ──────────────────────────────────────────────────────────────
    std::cout << "\n-- model: bundle --\n";
    {
        const fs::path root = tmpdir("bundle");
        const fs::path src  = root / "Photo.PNG";
        { std::ofstream(src, std::ios::binary) << "not really a png"; }

        Doc d;
        const auto f = build(d);
        const fs::path one = m::io::with_ext(root / "Novel");
        check("bundle: with_ext adds .noodle once", one.filename() == "Novel.noodle" &&
              m::io::with_ext(one) == one, one.string());
        const auto ref = m::io::import_image(one, src, f.ids[1]);
        check("bundle: import copies into images/ as <uuid>.<ext lowercased>",
              ref && ref->path == "images/" + f.ids[1] + ".png" && fs::exists(one / ref->path),
              ref ? ref->path : "nullopt");
        vb::set_image(d.j, d.map, f.ids[1], ref);
        const auto s = m::io::save(d.map, one);
        check("bundle: save ok", s.ok, s.error);
        check("bundle: map.json, images/, thumbs/, no .tmp left",
              m::io::is_bundle(one) && fs::is_directory(one / "images") && fs::is_directory(one / "thumbs") &&
              !fs::exists(one / "map.json.tmp"), "");
        check("bundle: created + modified stamped", !d.map.meta().created.empty() && !d.map.meta().modified.empty(), "");

        Doc back;
        const auto l = m::io::load(back.map, one);
        check("bundle: loads back, same map", l.ok && m::io::to_json(back.map) == m::io::to_json(d.map), l.error);
        check("bundle: no missing images", l.missing_images.empty(), "");

        const fs::path two = root / "Copy.noodle";
        const auto s2 = m::io::save(back.map, two, one);
        check("bundle: save-as copies the images across", s2.ok && fs::exists(two / ref->path), s2.error);

        fs::remove(two / ref->path);
        Doc gone;
        const auto l2 = m::io::load(gone.map, two);
        check("bundle: a missing image loads, and is reported",
              l2.ok && l2.missing_images == std::vector<std::string>{ref->path}, "");
        Doc none;
        check("bundle: a folder without map.json refuses", !m::io::load(none.map, root).ok && !m::io::is_bundle(root), "");
        std::error_code ec;
        fs::remove_all(root, ec);
    }

    // ── s003 (M2): the canvas's geometry and its gestures ──────────────────
    std::cout << "\n-- model: canvas (M2) --\n";
    {
        namespace cv = noodle::model::canvas;
        const cv::SizeFn size = [](const m::Idea&) { return cv::Size{100, 40}; };
        Doc d;
        const auto f = build(d);
        auto s = cv::arrange(d.map, m::views::kCanvas, size);
        check("canvas: every idea placed, none pinned -> all provisional",
              s.at.size() == 5 && s.provisional.size() == 5, std::to_string(s.at.size()));
        bool apart = true;
        for (std::size_t a = 0; a < s.blocks.size(); ++a)
            for (std::size_t b = a + 1; b < s.blocks.size(); ++b)
                if (s.box[s.blocks[a]].overlaps(s.box[s.blocks[b]])) apart = false;
        check("canvas: laid-out blocks do not overlap", apart, "");
        check("canvas: the container is a frame, not a block",
              s.frames == std::vector<std::string>{f.ids[3]} && s.blocks.size() == 4, "");
        auto fr = s.box[f.ids[3]];
        auto mb = s.box[f.ids[4]];
        check("canvas: the frame wraps its member, banner on top",
              fr.x < mb.x && fr.y + cv::kBanner < mb.y && fr.x + fr.w > mb.x + mb.w && fr.y + fr.h > mb.y + mb.h, "");
        check("canvas: arrange writes nothing", d.j.size() == 0 && d.map.pins(m::views::kCanvas).empty(), "");

        // A pin wins over the seed; the same map arranges the same way twice.
        vb::pin(d.j, d.map, m::views::kCanvas, f.ids[1], {500, 500, 0});
        s = cv::arrange(d.map, m::views::kCanvas, size);
        check("canvas: a pin is where it is drawn",
              s.at[f.ids[1]] == (m::Vec3{500, 500, 0}) && !s.provisional.contains(f.ids[1]), "");
        {
            auto ids0 = s.at[f.ids[0]], ids2 = s.at[f.ids[2]];
            vb::pin(d.j, d.map, m::views::kCanvas, f.ids[0], {-900, -900, 0});
            const auto moved = cv::arrange(d.map, m::views::kCanvas, size);
            check("canvas: pinning one idea moves no other",
                  moved.at.at(f.ids[2]) == ids2 && moved.at.at(f.ids[0]) == (m::Vec3{-900, -900, 0}), "");
            // s004: a thread is structure, so the layout may re-form around it
            // (M3) -- but pins stay put and blocks still do not overlap.
            const auto t = vb::add_thread(d.j, d.map, f.ids[2], f.ids[4], 50);
            const auto linked = cv::arrange(d.map, m::views::kCanvas, size);
            bool clean = true;
            for (std::size_t a = 0; a < linked.blocks.size(); ++a)
                for (std::size_t b = a + 1; b < linked.blocks.size(); ++b)
                    if (linked.box.at(linked.blocks[a]).overlaps(linked.box.at(linked.blocks[b]))) clean = false;
            check("canvas: a new thread re-forms the layout, pins stay, nothing overlaps",
                  !t.empty() && clean && linked.at.at(f.ids[0]) == (m::Vec3{-900, -900, 0}) &&
                  linked.at.at(f.ids[1]) == (m::Vec3{500, 500, 0}), "");
            d.j.undo();
            d.j.undo();
            check("canvas: ...and undo puts it back where the layout had it",
                  cv::arrange(d.map, m::views::kCanvas, size).at.at(f.ids[0]) == ids0, "");
        }
        check("canvas: arrange is deterministic",
              cv::arrange(d.map, m::views::kCanvas, size).box == s.box, "");

        // Hit: a block over its frame; the frame's empty part is the container.
        fr = s.box[f.ids[3]];
        mb = s.box[f.ids[4]];
        check("canvas: hit a block", cv::hit(s, d.map, mb.cx(), mb.cy()) == f.ids[4], "");
        check("canvas: hit the frame's banner -> the container",
              cv::hit(s, d.map, fr.x + 4, fr.y + 4) == f.ids[3], "");
        check("canvas: hit nothing", cv::hit(s, d.map, -1e6, -1e6).empty(), "");

        // A member being dragged does not stretch the frame it is leaving.
        const m::Vec3 was = s.at[f.ids[4]];
        vb::pin(d.j, d.map, m::views::kCanvas, f.ids[4], {fr.cx(), fr.cy() + 2000, 0});
        const auto held = cv::arrange(d.map, m::views::kCanvas, size, {{f.ids[4], was}});
        check("canvas: a dragged member leaves its frame where it was", held.box.at(f.ids[3]) == fr, "");
        check("canvas: ...and the frame follows it once let go",
              cv::arrange(d.map, m::views::kCanvas, size).box.at(f.ids[3]).contains(fr.cx(), fr.cy() + 2000), "");
        const auto& hf = held.box.at(f.ids[3]);
        check("canvas: drop on the frame -> into it", cv::drop_target(held, d.map, hf.cx(), hf.cy(), {f.ids[1]}) == f.ids[3], "");
        check("canvas: drop outside -> top level", cv::drop_target(held, d.map, -1e6, 0, {f.ids[1]}).empty(), "");
        check("canvas: a container never drops into itself",
              cv::drop_target(held, d.map, hf.cx(), hf.cy(), {f.ids[3]}).empty(), "");

        // free_spot never lands on a block.
        const auto spot = cv::free_spot(s, s.at[f.ids[0]], {100, 40});
        const cv::Rect sr{spot.x - 50, spot.y - 20, 100, 40};
        bool clear = true;
        for (const auto& b : s.blocks) if (s.box[b].overlaps(sr)) clear = false;
        check("canvas: free_spot is free", clear, "");
        check("canvas: rubber band picks what is wholly inside",
              cv::inside(s, d.map, s.box[f.ids[1]]) == std::vector<std::string>{f.ids[1]}, "");
    }
    {
        // The journal: inside a gesture, a run() that names a record the
        // gesture never listed still undoes WITH the gesture (drop into a box).
        Doc d;
        const auto f = build(d);
        const std::string before = snap(d.map);
        vb::drag_begin(d.j, d.map, m::views::kCanvas, {f.ids[1]});
        vb::drag_to(d.j, d.map, m::views::kCanvas, f.ids[1], {9, 9, 0});
        vb::move_into(d.j, d.map, {f.ids[1]}, f.ids[3]);
        vb::drag_end(d.j);
        check("gesture: drag + drop-into is one step", d.j.size() == 1 && d.map.idea(f.ids[1])->container == f.ids[3], "");
        d.j.undo();
        check("gesture: undo takes the pin AND the container back", snap(d.map) == before, "");
        d.j.redo();
        d.j.undo();
        vb::drag_begin(d.j, d.map, m::views::kCanvas, {f.ids[1]});
        vb::move_into(d.j, d.map, {f.ids[1]}, f.ids[3]);
        d.j.cancel();
        check("gesture: Escape puts an unlisted record back too", snap(d.map) == before && d.map.strays() == 0, "");
        const auto id = vb::add_idea(d.j, d.map, {.title = "At", .view = m::views::kCanvas, .at = m::Vec3{7, 8, 0}});
        check("add_idea at: pinned in the same step",
              d.map.pin(m::views::kCanvas, id) == m::Vec3{7, 8, 0} && d.j.undo_label() == "Add “At”", "");
        d.j.undo();
        check("add_idea at: one undo removes idea and pin", snap(d.map) == before, "");
    }
}
