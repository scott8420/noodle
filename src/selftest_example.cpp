// selftest_example -- s005: the HSV example map, headless. Called from
// noodle_selftest's main().
//
//   * hsv()      -- the conversion: primaries, secondaries, greys, wrap, clamp;
//   * the map    -- valid, every kind, three containers with their swatches,
//                   swatches coloured by their own HSV, a spread of weights,
//                   the heaviest thread from the core to Hue, deterministic;
//   * the file   -- JSON round trip; the shipped resources/examples/HSV.noodle
//                   is byte-for-byte what build_hsv() writes (drift check);
//   * the canvas -- it arranges with every idea placed, swatches in frames.
//
// Regenerate the shipped copy after editing Examples.cpp:
//   ./noodle_selftest --write-hsv <noodle>/resources/examples/HSV.noodle

#include "model/CanvasGeom.hpp"
#include "model/Examples.hpp"
#include "model/Map.hpp"
#include "model/io/Bundle.hpp"
#include "model/io/Json.hpp"

#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <set>
#include <sstream>
#include <string>

namespace m  = noodle::model;
namespace ex = noodle::model::examples;
namespace cv = noodle::model::canvas;

using Check = std::function<void(const std::string&, bool, const std::string&)>;

namespace {

std::string hex(m::Colour c) {
    char b[8];
    std::snprintf(b, sizeof b, "%02x%02x%02x", c.r, c.g, c.b);
    return b;
}

const m::Idea* by_title(const m::Map& map, const std::string& t) {
    for (const auto* i : map.ideas()) if (i->title == t) return i;
    return nullptr;
}

}  // namespace

// Write the example bundle (map.json only) to `dir`. Used by --write-hsv.
bool write_hsv_example(const std::string& dir) {
    m::Map map;
    ex::build_hsv(map);
    std::filesystem::create_directories(dir);
    std::ofstream out(std::filesystem::path(dir) / "map.json", std::ios::binary);
    out << m::io::to_json(map);
    return static_cast<bool>(out);
}

void example_selftest(const Check& check) {
    std::cout << "\n-- example: hsv() --\n";
    {
        check("hsv: primaries", hex(ex::hsv(0, 1, 1)) == "ff0000" && hex(ex::hsv(120, 1, 1)) == "00ff00" &&
              hex(ex::hsv(240, 1, 1)) == "0000ff", "");
        check("hsv: secondaries", hex(ex::hsv(60, 1, 1)) == "ffff00" && hex(ex::hsv(180, 1, 1)) == "00ffff" &&
              hex(ex::hsv(300, 1, 1)) == "ff00ff", "");
        check("hsv: S = 0 is a grey of V, any hue", hex(ex::hsv(0, 0, 0.5)) == "808080" &&
              hex(ex::hsv(200, 0, 0.5)) == "808080", hex(ex::hsv(0, 0, 0.5)));
        check("hsv: V = 0 is black, any hue or saturation", hex(ex::hsv(77, 0.9, 0)) == "000000", "");
        check("hsv: hue wraps (360 = 0, -120 = 240)", ex::hsv(360, 1, 1) == ex::hsv(0, 1, 1) &&
              ex::hsv(-120, 1, 1) == ex::hsv(240, 1, 1), "");
        check("hsv: s and v clamp", ex::hsv(30, 2, 3) == ex::hsv(30, 1, 1) && ex::hsv(30, -1, 0.5) == ex::hsv(0, 0, 0.5), "");
        check("hsv: in-between hue (30 = orange)", hex(ex::hsv(30, 1, 1)) == "ff8000", hex(ex::hsv(30, 1, 1)));
    }

    std::cout << "\n-- example: the HSV map --\n";
    m::Map map;
    ex::build_hsv(map);
    {
        check("map: valid", map.validate().empty(), map.validate());
        check("map: titled", map.title() == "HSV colour model", map.title());
        check("map: built as a load, not steps (no strays)", map.strays() == 0, "");
        std::set<m::Kind> kinds;
        std::set<m::Shape> shapes;
        for (const auto* i : map.ideas()) { kinds.insert(i->kind); shapes.insert(i->shape); }
        check("map: every kind is shown", kinds.size() == m::kAllKinds.size(), std::to_string(kinds.size()));
        check("map: at least five shapes are shown", shapes.size() >= 5, std::to_string(shapes.size()));
        const auto* core = map.idea(map.focus());
        check("map: focus is the HSV core", core && core->kind == m::Kind::Core && core->title == "HSV colour model", "");
        check("map: about 30 ideas", map.idea_count() >= 25 && map.idea_count() <= 40, std::to_string(map.idea_count()));

        const auto* wheel = by_title(map, "Hue wheel");
        const auto* sr = by_title(map, "Saturation ramp");
        const auto* vr = by_title(map, "Value ramp");
        check("map: three containers", wheel && sr && vr && wheel->kind == m::Kind::Container &&
              sr->kind == m::Kind::Container && vr->kind == m::Kind::Container, "");
        if (wheel && sr && vr) {
            const auto wm = map.members(wheel->id);
            check("map: the wheel holds six hues", wm.size() == 6, std::to_string(wm.size()));
            bool coloured = wm.size() == 6;
            for (std::size_t k = 0; k < wm.size() && k < 6; ++k)
                coloured = coloured && wm[k]->colour && *wm[k]->colour == ex::hsv(60.0 * static_cast<double>(k), 1, 1);
            check("map: each hue is coloured by its own HSV (60 deg steps)", coloured, "");
            int ring = 0;
            for (std::size_t k = 0; k < wm.size(); ++k)
                if (map.thread_between(wm[k]->id, wm[(k + 1) % wm.size()]->id)) ++ring;
            check("map: the hues are threaded in a closed ring", ring == 6, std::to_string(ring));
            const auto* comp = wm.size() == 6 ? map.thread_between(wm[0]->id, wm[3]->id) : nullptr;
            check("map: complements are joined, lighter than the ring", comp && comp->weight < 1, "");
            check("map: the ramps hold three swatches each",
                  map.members(sr->id).size() == 3 && map.members(vr->id).size() == 3, "");
            const auto* grey = by_title(map, "S 0 % · grey");
            const auto* blk = by_title(map, "V 0 % · black");
            check("map: S 0 % is grey, V 0 % is black",
                  grey && grey->colour && grey->colour->r == grey->colour->g && grey->colour->g == grey->colour->b &&
                  blk && blk->colour && hex(*blk->colour) == "000000", "");
        }

        std::set<double> weights;
        for (const auto* t : map.threads()) weights.insert(t->weight);
        check("map: at least four different weights", weights.size() >= 4, std::to_string(weights.size()));
        const m::Thread* heaviest = nullptr;
        if (core)
            for (const auto* t : map.threads_of(core->id))
                if (!heaviest || t->weight > heaviest->weight) heaviest = t;
        const auto* hue = by_title(map, "Hue");
        check("map: the core's heaviest thread goes to Hue",
              heaviest && hue && (heaviest->a == hue->id || heaviest->b == hue->id), "");
        bool chosen = true, noted = true;
        for (const auto* i : map.ideas()) { chosen = chosen && !i->kind_auto; noted = noted && !i->notes.empty(); }
        check("map: every kind is chosen (not guessed) and every idea has notes", chosen && noted, "");
        bool crosses = false;   // a thread from outside a container to a member
        for (const auto* t : map.threads()) {
            const auto *a = map.idea(t->a), *b = map.idea(t->b);
            if (a && b && a->container != b->container) crosses = true;
        }
        check("map: some threads cross a container wall", crosses, "");
    }

    std::cout << "\n-- example: the file --\n";
    {
        const std::string j1 = m::io::to_json(map);
        m::Map again;
        ex::build_hsv(again);
        check("file: two builds write the same bytes", m::io::to_json(again) == j1, "");
        m::Map back;
        const auto r = m::io::from_json(back, j1);
        check("file: JSON round trip", r.ok && m::io::to_json(back) == j1, r.error);

#ifdef NOODLE_SOURCE_DIR
        const auto dir = std::filesystem::path(NOODLE_SOURCE_DIR) / "resources/examples/HSV.noodle";
        std::ifstream in(dir / "map.json", std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        check("file: the shipped HSV.noodle is what build_hsv() writes (regenerate: --write-hsv)",
              in && ss.str() == j1, dir.string());
        m::Map loaded;
        const auto bl = m::io::load(loaded, dir);
        check("file: the shipped bundle opens", bl.ok && loaded.idea_count() == map.idea_count(), bl.error);
#else
        check("file: shipped copy not checked (built without NOODLE_SOURCE_DIR)", true, "");
#endif
    }

    std::cout << "\n-- example: on the canvas --\n";
    {
        const auto s = cv::arrange(map, m::views::kCanvas, [](const m::Idea& i) {
            return cv::Size{std::max(90.0, 8.0 * static_cast<double>(i.title.size())), 40};
        });
        check("canvas: every idea is placed", s.box.size() == map.idea_count(),
              std::to_string(s.box.size()) + " / " + std::to_string(map.idea_count()));
        check("canvas: three frames, the rest blocks", s.frames.size() == 3 && s.blocks.size() == map.idea_count() - 3, "");
        bool inside = true;
        for (const auto* i : map.ideas()) {
            if (i->container.empty()) continue;
            const auto& f = s.box.at(i->container);
            const auto& b = s.box.at(i->id);
            inside = inside && b.x >= f.x - 0.5 && b.y >= f.y - 0.5 && b.x + b.w <= f.x + f.w + 0.5 &&
                     b.y + b.h <= f.y + f.h + 0.5;
        }
        check("canvas: every swatch sits inside its frame", inside, "");
    }
}
