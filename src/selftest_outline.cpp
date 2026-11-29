// selftest_outline -- s011 (M7): the Outline / Board order and the filters,
// headless. Called from noodle_selftest's main().
//
//   * the focus is the first root; an idea hangs under its neighbour one hop
//     nearer; siblings in creation order; the heaviest thread wins a tie;
//   * a new focus re-reads the same threads as a different outline, and
//     nothing in the map changes;
//   * a container's members come first under it, round its own focus, then
//     its thread-children; a thread into a container lifts to the container;
//   * clusters the focus cannot reach follow, unreached;
//   * filters: a hidden kind is gone with its threads, a hidden container's
//     members move up; the presets; counts;
//   * order() is depth first and covers every shown idea exactly once;
//   * deterministic, and build() writes nothing.

#include "model/Layout.hpp"
#include "model/Map.hpp"
#include "model/Outline.hpp"
#include "model/Verbs.hpp"
#include "model/io/Json.hpp"

#include <algorithm>
#include <functional>
#include <set>
#include <string>

namespace m  = noodle::model;
namespace ol = noodle::model::outline;
namespace vb = noodle::model::verbs;

using Check = std::function<void(const std::string&, bool, const std::string&)>;

namespace {

struct Doc {
    m::Map        map;
    m::MapJournal j{map};
    Doc() {
        map.ids().seed(41);
        map.set_door([this] { return j.open(); });
    }
    m::Uuid add(const std::string& t, const m::Uuid& from = {}, std::optional<m::Uuid> in = std::nullopt,
                std::optional<m::Kind> k = std::nullopt, double w = 1) {
        vb::NewIdea n;
        n.title = t;
        n.from = from;
        n.container = in;
        n.kind = k;
        n.weight = w;
        return vb::add_idea(j, map, n);
    }
    std::string title(const m::Uuid& id) const { return id.empty() ? "<root>" : map.idea(id)->title; }
    std::string kids(const ol::Tree& t, const m::Uuid& id) const {
        std::string s;
        if (auto it = t.kids.find(id); it != t.kids.end())
            for (const auto& k : it->second) s += (s.empty() ? "" : ",") + title(k);
        return s;
    }
    std::string order(const ol::Tree& t) const {
        std::string s;
        for (const auto& k : t.order()) s += (s.empty() ? "" : ",") + title(k);
        return s;
    }
};

}  // namespace

void outline_selftest(const Check& check) {
    const m::ViewId V = m::views::kOutline;

    // ── the shape: hop order from the focus ─────────────────────────────────
    {
        Doc d;
        const auto colour = d.add("Colour");
        const auto red = d.add("Red", colour);
        const auto green = d.add("Green", colour);
        const auto blue = d.add("Blue", colour);
        const auto yellow = d.add("Yellow", red);
        vb::add_thread(d.j, d.map, yellow, green, 3.0);   // heavier: Yellow hangs under Green
        const auto lone = d.add("Lone");                    // its own cluster
        d.map.set_focus(colour);
        const std::string before = noodle::model::io::to_json(d.map);

        const ol::Tree t = ol::build(d.map, V);
        check("outline: the focus is the first root, the lone cluster after it",
              d.kids(t, "") == "Colour,Lone", d.kids(t, ""));
        check("outline: shell 1 under the focus, creation order", d.kids(t, colour) == "Red,Green,Blue", d.kids(t, colour));
        check("outline: two parents -> the heavier thread wins", t.parent.at(yellow) == green && d.kids(t, red).empty(),
              d.title(t.parent.at(yellow)));
        check("outline: hops from the focus", t.hop.at(colour) == 0 && t.hop.at(red) == 1 && t.hop.at(yellow) == 2, "");
        check("outline: depth", t.depth(colour) == 0 && t.depth(yellow) == 2 && t.depth(lone) == 0, "");
        check("outline: reached / unreached", t.reached.at(yellow) && !t.reached.at(lone), "");
        check("outline: order() is depth first", d.order(t) == "Colour,Red,Green,Yellow,Blue,Lone", d.order(t));
        const auto all = t.order();
        check("outline: every idea exactly once", all.size() == d.map.idea_count() &&
              std::set<m::Uuid>(all.begin(), all.end()).size() == d.map.idea_count(), "");
        check("outline: top focus reported", t.focus == colour, "");
        check("outline: build() writes nothing", noodle::model::io::to_json(d.map) == before, "");
        check("outline: deterministic", d.order(ol::build(d.map, V)) == d.order(t), "");

        // Equal weights: the earlier-made parent wins.
        vb::set_weight(d.j, d.map, d.map.thread_between(yellow, green)->id, 1.0);
        const ol::Tree e = ol::build(d.map, V);
        check("outline: a tie -> the earlier parent", e.parent.at(yellow) == red, d.title(e.parent.at(yellow)));

        // A new focus re-reads the same threads.
        d.map.set_focus(yellow);
        const ol::Tree f = ol::build(d.map, V);
        check("outline: refocus -- the new focus is the root", d.kids(f, "") == "Yellow,Lone", d.kids(f, ""));
        check("outline: refocus -- Red and Green now one hop out", d.kids(f, yellow) == "Red,Green", d.kids(f, yellow));
        check("outline: refocus -- Colour two out, Blue three", f.hop.at(colour) == 2 && f.hop.at(blue) == 3, "");
    }

    // ── containers: members first, round their own focus ────────────────────
    {
        Doc d;
        const auto story = d.add("Story");
        const auto box = d.add("Cast", story, std::nullopt, m::Kind::Container);
        const auto hero = d.add("Hero", {}, box);           // a Core inside: the level's focus
        const auto foe = d.add("Foe", hero);
        const auto ally = d.add("Ally", hero);
        const auto plot = d.add("Plot", story);
        vb::add_thread(d.j, d.map, plot, foe);              // into the box: lifts to Cast at the top
        const auto twist = d.add("Twist", box, m::Uuid{});   // top level, threaded to the container itself
        d.map.set_focus(story);

        const ol::Tree t = ol::build(d.map, V);
        check("containers: the member level hangs first under its container",
              d.kids(t, box).rfind("Hero", 0) == 0, d.kids(t, box));
        check("containers: then its thread-children", d.kids(t, box) == "Hero,Twist", d.kids(t, box));
        check("containers: inside, round its own focus", d.kids(t, hero) == "Foe,Ally", d.kids(t, hero));
        check("containers: member flag", t.member.at(hero) && !t.member.at(twist) && !t.member.at(foe), "");
        check("containers: a thread into the box lifts to the box (Plot is not under Foe)",
              t.parent.at(plot) == story && d.kids(t, story) == "Cast,Plot", d.kids(t, story));
        check("containers: hops count inside the level", t.hop.at(hero) == 0 && t.hop.at(foe) == 1, "");
        check("containers: order", d.order(t) == "Story,Cast,Hero,Foe,Ally,Twist,Plot", d.order(t));

        // Filters, exactly as Layout's.
        d.map.view_mut(V).filter.hidden = {m::Kind::Container};
        const ol::Tree h = ol::build(d.map, V);
        check("filter: a hidden container is gone", !h.shows(box), "");
        check("filter: its members move up to the top level, read by their threads",
              h.shows(hero) && !h.member.at(hero) && d.order(h) == "Story,Plot,Foe,Hero,Ally,Twist", d.order(h));
        check("filter: other views are untouched", ol::build(d.map, m::views::kBoard).shows(box), "");
        check("filter: hidden_count", ol::hidden_count(d.map, V) == 1, std::to_string(ol::hidden_count(d.map, V)));

        d.map.view_mut(V).filter = ol::cores_only();
        const ol::Tree c = ol::build(d.map, V);
        std::string kinds;
        for (const auto& id : c.order()) kinds += std::string(m::kind_name(d.map.idea(id)->kind)).substr(0, 2) + ",";
        check("filter: cores only shows cores and containers", kinds.find("pa") == std::string::npos &&
              kinds.find("em") == std::string::npos && c.shows(story) && c.shows(box), kinds);
        check("filter: a hidden idea takes its threads with it", c.reached.contains(story), "");
        d.map.view_mut(V).filter = ol::no_embellishments();
        const auto ideas = d.map.ideas();
        check("filter: no embellishments", ol::no_embellishments().hidden == std::set<m::Kind>{m::Kind::Embellishment} &&
              ol::hidden_count(d.map, V) == static_cast<int>(std::count_if(ideas.begin(), ideas.end(),
                  [](const m::Idea* i) { return i->kind == m::Kind::Embellishment; })), "");
        d.map.view_mut(V).filter = ol::everything();
        check("filter: everything shows all", ol::build(d.map, V).order().size() == d.map.idea_count(), "");

        const auto n = ol::kind_counts(d.map);
        int sum = 0;
        for (const auto& [k, v] : n) sum += v;
        check("counts: every kind, adding up", n.size() == 4 && sum == static_cast<int>(d.map.idea_count()) &&
              n.at(m::Kind::Container) == 1, "");
    }

    // ── the graph is Layout's: same focus per level ─────────────────────────
    {
        Doc d;
        const auto a = d.add("A");
        const auto b = d.add("B", a);
        const auto box = d.add("Box", b, std::nullopt, m::Kind::Container);
        d.add("In1", {}, box, m::Kind::Part);
        const auto in2 = d.add("In2", {}, box, m::Kind::Part);
        vb::add_thread(d.j, d.map, in2, d.map.members(box).front()->id, 4.0);
        d.map.set_focus(b);
        const auto g = m::Layout::graph(d.map, V);
        m::Layout::Options o;
        o.view = V;
        const auto r = m::Layout::run(d.map, o);
        bool same = true;
        for (const auto& [id, f] : r.focus_of) same = same && g.levels.at(id).focus == f;
        check("graph: each level's focus is the one Layout uses", same && g.levels.at("").focus == b, "");
        check("graph: the focus's cluster first, its root the focus",
              g.levels.at("").roots.front() == b && g.levels.at("").comps.size() == 1, "");
        check("graph: in a container with no Core, the most-threaded member",
              g.levels.at(box).focus == r.focus_of.at(box), "");
        const ol::Tree t = ol::build(d.map, V);
        check("graph: outline roots follow it", d.kids(t, "") == "B" && d.kids(t, b) == "A,Box", d.kids(t, b));
    }

    // ── an empty map ────────────────────────────────────────────────────────
    {
        Doc d;
        const ol::Tree t = ol::build(d.map, V);
        check("outline: an empty map -> no rows", t.order().empty() && t.focus.empty(), "");
    }
}
