// selftest_folio -- s013 (M9): libs/noodlefmt held to Noodle's model. Called
// from noodle_selftest's main(). (The library's own tests are
// libs/noodlefmt/tests; these are the ones only Noodle can run.)
//
//   * one schema: to_json() IS noodlefmt::write() of the model's map, and
//     what noodlefmt reads back is the same map, field for field;
//   * a map.json Noodle writes reads in noodlefmt with no Noodle code (the
//     bundle on disk, as Folio will open it) and passes its check();
//   * the outline Folio gets is the Outline view's, row for row -- depth,
//     parent, reached, member -- on the HSV example, hand-made maps with
//     containers and lone clusters, many random maps, with and without
//     filters, from more than one focus.

#include "model/Examples.hpp"
#include "model/Map.hpp"
#include "model/Outline.hpp"
#include "model/Verbs.hpp"
#include "model/io/Bundle.hpp"
#include "model/io/Json.hpp"
#include "noodlefmt/noodlefmt.hpp"

#include <filesystem>
#include <functional>
#include <random>
#include <string>
#include <unistd.h>

namespace m  = noodle::model;
namespace nf = noodlefmt;
namespace ol = noodle::model::outline;
namespace vb = noodle::model::verbs;

using Check = std::function<void(const std::string&, bool, const std::string&)>;

namespace {

struct Doc {
    m::Map        map;
    m::MapJournal j{map};
    explicit Doc(int seed = 53) {
        map.ids().seed(seed);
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
};

// The model's outline as text: one row per idea, depth first.
std::string model_rows(const m::Map& map, const m::ViewId& v) {
    const ol::Tree t = ol::build(map, v);
    std::string s;
    for (const auto& id : t.order()) {
        s += std::to_string(t.depth(id)) + " " + map.idea(id)->title + " <" + t.parent.at(id) + "> " +
             (t.reached.at(id) ? "r" : "-") + (t.member.at(id) ? "m" : "-") + "\n";
    }
    return s;
}
std::string fmt_rows(const nf::Map& f, std::string_view focus, const std::set<nf::Kind>& hidden) {
    std::string s;
    for (const auto& r : nf::outline(f, focus, hidden))
        s += std::to_string(r.depth) + " " + r.idea->title + " <" + r.parent + "> " + (r.reached ? "r" : "-") +
             (r.member ? "m" : "-") + "\n";
    return s;
}
std::set<nf::Kind> hidden_of(const m::Map& map, const m::ViewId& v) {
    std::set<nf::Kind> h;
    for (m::Kind k : map.view(v).filter.hidden) h.insert(*nf::kind_from(m::kind_name(k)));
    return h;
}
// Same outline? (The view's own filter, the map's focus.)
bool same_outline(const m::Map& map, const m::ViewId& v, std::string* why) {
    const std::string a = model_rows(map, v), b = fmt_rows(m::io::to_format(map), {}, hidden_of(map, v));
    if (a != b && why) *why = "model:\n" + a + "noodlefmt:\n" + b;
    return a == b;
}

// A random map: ideas off earlier ones, some containers (nested), some free,
// extra threads with weights, a random focus.
void random_map(Doc& d, std::mt19937& rng, int n) {
    std::vector<m::Uuid> ids, boxes;
    const auto pick = [&](const std::vector<m::Uuid>& v) { return v[std::uniform_int_distribution<std::size_t>(0, v.size() - 1)(rng)]; };
    std::uniform_real_distribution<double> u(0, 1);
    for (int k = 0; k < n; ++k) {
        const bool box = u(rng) < 0.18;
        std::optional<m::Uuid> in;
        if (!boxes.empty() && u(rng) < 0.45) in = pick(boxes);
        m::Uuid from;
        if (!ids.empty() && u(rng) < 0.8) from = pick(ids);
        std::optional<m::Kind> kind;
        if (box) kind = m::Kind::Container;
        else if (u(rng) < 0.15) kind = m::Kind::Core;
        const double w = 0.5 + 3 * u(rng);
        const m::Uuid id = d.add("i" + std::to_string(k), from, in, kind, std::round(w * 4) / 4);
        if (id.empty()) continue;
        ids.push_back(id);
        if (box) boxes.push_back(id);
    }
    for (int k = 0; k < n / 3 && ids.size() > 2; ++k) {
        const auto a = pick(ids), b = pick(ids);
        if (a != b) vb::add_thread(d.j, d.map, a, b, std::round((0.5 + 2 * u(rng)) * 4) / 4);
    }
    if (!ids.empty() && u(rng) < 0.7) d.map.set_focus(pick(ids));
}

}  // namespace

void folio_selftest(const Check& check) {
    // ── one schema ──────────────────────────────────────────────────────────
    {
        m::Map hsv;
        m::examples::build_hsv(hsv);
        const nf::Map f = m::io::to_format(hsv);
        check("folio: to_json is noodlefmt::write of the map", m::io::to_json(hsv) == nf::write(f), "");
        nf::Map back;
        const auto r = nf::parse(m::io::to_json(hsv), back);
        check("folio: noodlefmt reads what Noodle writes", r.ok && back == f, r.error);
        check("folio: and it keeps the map's rules", nf::check(back).ok, nf::check(back).error);
        check("folio: every idea and thread there", back.ideas.size() == hsv.idea_count() &&
                                                     back.threads.size() == hsv.thread_count(), "");
        bool same = true;
        for (const auto* i : hsv.ideas()) {
            const nf::Idea* o = back.idea(i->id);
            same = same && o && o->title == i->title && o->notes == i->notes &&
                   nf::name(o->kind) == m::kind_name(i->kind) && o->container == i->container;
        }
        check("folio: titles, notes, kinds, containers field for field", same, "");
    }
    // ── the bundle on disk, read with no Noodle code ────────────────────────
    {
        Doc d;
        const auto core = d.add("Novel");
        const auto cast = d.add("Cast", core, std::nullopt, m::Kind::Container);
        d.add("Ada", core, cast);
        d.add("Bram", core, cast);
        d.add("Setting \xe2\x80\x94 \"the harbour\"", core);
        const auto dir = std::filesystem::temp_directory_path() / ("noodle_folio_" + std::to_string(::getpid())) / "Novel.noodle";
        const auto s = m::io::save(d.map, dir);
        nf::Map f;
        const auto r = nf::read_bundle(dir, f);
        check("folio: read_bundle opens a saved .noodle", s.ok && r.ok, s.error + r.error);
        check("folio: ... the same map Noodle saved", r.ok && nf::write(f) == m::io::to_json(d.map), "");
        check("folio: is_bundle", nf::is_bundle(dir), "");
        std::filesystem::remove_all(dir.parent_path());
    }
    // ── the outline: Folio's reading == the Outline view's ──────────────────
    {
        m::Map hsv;
        m::examples::build_hsv(hsv);
        std::string why;
        check("folio: outline == the Outline view (HSV)", same_outline(hsv, m::views::kOutline, &why), why);
        hsv.view_mut(m::views::kOutline).filter = ol::no_embellishments();
        check("folio: ... with embellishments hidden", same_outline(hsv, m::views::kOutline, &why), why);
        hsv.view_mut(m::views::kOutline).filter.hidden = {m::Kind::Container};
        check("folio: ... with containers hidden (members move up)", same_outline(hsv, m::views::kOutline, &why), why);
        hsv.view_mut(m::views::kOutline).filter = {};
        bool all = true;
        for (const auto* i : hsv.ideas()) {
            hsv.set_focus(i->id);
            if (!same_outline(hsv, m::views::kOutline, &why)) { all = false; break; }
        }
        check("folio: ... from every idea of HSV as the focus", all, why);
    }
    {
        Doc d;
        const auto sun = d.add("Sun");
        const auto inner = d.add("Inner", sun, std::nullopt, m::Kind::Container);
        const auto merc = d.add("Mercury", sun, inner);
        d.add("Venus", merc, inner, std::nullopt, 2);
        const auto earth = d.add("Earth", {}, inner);
        d.add("Moon", earth);
        d.add("Comet");
        std::string why;
        check("folio: outline == the Outline view (containers, lone clusters)", same_outline(d.map, m::views::kOutline, &why), why);
    }
    {
        std::mt19937 rng(2013);
        int ok = 0, n = 0;
        std::string why;
        for (int k = 0; k < 60; ++k) {
            Doc d(100 + k);
            random_map(d, rng, 6 + k % 25);
            ++n;
            if (k % 4 == 1) d.map.view_mut(m::views::kOutline).filter = ol::cores_only();
            if (k % 4 == 2) d.map.view_mut(m::views::kOutline).filter.hidden = {m::Kind::Container};
            std::string w;
            if (same_outline(d.map, m::views::kOutline, &w)) ++ok;
            else if (why.empty()) why = "map " + std::to_string(k) + ":\n" + w;
        }
        check("folio: outline == the Outline view on 60 random maps (" + std::to_string(ok) + "/" + std::to_string(n) + ")",
              ok == n, why);
    }
}
