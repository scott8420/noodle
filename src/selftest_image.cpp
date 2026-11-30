// selftest_image -- s014: pictures on ideas (R1.4 / R1.5), headless. Called
// from noodle_selftest's main().
//
//   * the geometry: thumb_fit keeps the aspect, fits the box, caps upscaling;
//     block_for with no picture is the s003 rule exactly, with one it holds
//     the picture (globe: its corners) and the title; block_parts stacks them
//     inside the block;
//   * the bundle: a second picture for the same idea never overwrites the
//     first (undo finds it), the same bytes are reused, a re-import of a
//     bundle's own file is itself; is_image_name; unsaved_dir;
//   * the round trip: add -> save -> load -> undo -> redo keeps the right
//     file under the right idea; an unsaved map's pictures go across on Save.

#include "model/CanvasGeom.hpp"
#include "model/Map.hpp"
#include "model/Verbs.hpp"
#include "model/io/Bundle.hpp"
#include "model/io/Json.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>

namespace m  = noodle::model;
namespace cv = noodle::model::canvas;
namespace vb = noodle::model::verbs;
namespace fs = std::filesystem;

using Check = std::function<void(const std::string&, bool, const std::string&)>;

namespace {

std::string num(double v) { std::ostringstream s; s << v; return s.str(); }
std::string sz(cv::Size s) { return num(s.w) + "x" + num(s.h); }

fs::path fresh(const std::string& name) {
    const fs::path p = fs::temp_directory_path() / ("noodle_selftest_" + name);
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p;
}
void put(const fs::path& p, const std::string& bytes) { std::ofstream(p, std::ios::binary) << bytes; }
std::string get(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

// The s003 block rule, written out again so block_for is held to it.
cv::Size s003(cv::Size t, m::Shape s) {
    cv::Size o;
    switch (s) {
        case m::Shape::Rect:  o = {t.w + 26, t.h + 16}; break;
        case m::Shape::Cloud: o = {t.w + 52, t.h + 38}; break;
        case m::Shape::Globe: { const double d = std::max(t.w + 30, t.h + 30) * 1.04; o = {d, d}; break; }
        default:              o = {t.w + 32, t.h + 20}; break;
    }
    o.w = std::max(o.w, 72.0);
    o.h = std::max(o.h, 34.0);
    return o;
}

const m::Shape kShapes[] = {m::Shape::Rounded, m::Shape::Rect, m::Shape::Cloud, m::Shape::Globe,
                            m::Shape::Sphere, m::Shape::Box};

}  // namespace

void image_selftest(const Check& check) {
    std::cout << "\n-- s014: images --\n";

    // ── thumb_fit ───────────────────────────────────────────────────────────
    {
        const auto photo = cv::thumb_fit(4000, 3000, cv::kThumbMaxW, cv::kThumbMaxH);
        check("image: a 4:3 photo fits the block's box, aspect kept",
              photo.w <= cv::kThumbMaxW && photo.h <= cv::kThumbMaxH &&
              (photo.w == cv::kThumbMaxW || photo.h == cv::kThumbMaxH) &&
              std::abs(photo.w / photo.h - 4.0 / 3) < 0.02, sz(photo));
        const auto tall = cv::thumb_fit(600, 2400, cv::kThumbMaxW, cv::kThumbMaxH);
        check("image: a tall one is height-bound", tall.h == cv::kThumbMaxH && tall.w < cv::kThumbMaxW, sz(tall));
        const auto icon = cv::thumb_fit(16, 16, cv::kThumbMaxW, cv::kThumbMaxH);
        check("image: a 16 px icon grows, but at most 3x", icon.w == 48 && icon.h == 48, sz(icon));
        const auto none = cv::thumb_fit(0, 100, cv::kThumbMaxW, cv::kThumbMaxH);
        check("image: no size -> no thumb", none.w == 0 && none.h == 0, sz(none));
        const auto sliver = cv::thumb_fit(10000, 2, cv::kThumbMaxW, cv::kThumbMaxH);
        check("image: a sliver is still at least 1 px high", sliver.h >= 1 && sliver.w <= cv::kThumbMaxW, sz(sliver));
        const auto card = cv::thumb_fit(4000, 3000, cv::kCardImgW, cv::kCardImgH);
        check("image: the hint card's picture is bigger than the block's", card.w > photo.w && card.w <= cv::kCardImgW,
              sz(card));
    }

    // ── block_for / block_parts ─────────────────────────────────────────────
    {
        bool same = true;
        std::string why;
        for (auto s : kShapes)
            for (cv::Size t : {cv::Size{10, 14}, cv::Size{60, 18}, cv::Size{168, 72}}) {
                const auto a = cv::block_for(t, s), b = s003(t, s);
                if (std::abs(a.w - b.w) > 1e-9 || std::abs(a.h - b.h) > 1e-9) {
                    same = false;
                    why = std::string(m::shape_name(s)) + " " + sz(t) + ": " + sz(a) + " vs " + sz(b);
                }
            }
        check("image: no picture -> block_for is the s003 rule, every shape", same, why);

        const cv::Size text{80, 18}, th{150, 100};
        bool holds = true, grows = true;
        why.clear();
        for (auto s : kShapes) {
            const auto b = cv::block_for(text, s, th);
            if (b.h <= cv::block_for(text, s).h) { grows = false; why = m::shape_name(s); }
            const cv::Rect box{0, 0, b.w, b.h};
            const auto p = cv::block_parts(box, text, th);
            const auto& r = p.thumb;
            bool in;
            if (s == m::Shape::Globe) {   // every corner inside the circle
                in = true;
                for (double x : {r.x, r.x + r.w})
                    for (double y : {r.y, r.y + r.h})
                        in = in && std::hypot(x - box.cx(), y - box.cy()) <= b.w / 2;
            } else {
                in = r.x >= 0 && r.y >= 0 && r.x + r.w <= b.w && r.y + r.h <= b.h;
            }
            if (!in) { holds = false; why = std::string(m::shape_name(s)) + " " + sz(b); }
        }
        check("image: a picture makes every shape taller", grows, why);
        check("image: the picture lies inside the block (a globe holds its corners)", holds, why);

        const cv::Rect box{10, 20, 200, 160};
        const auto p = cv::block_parts(box, text, th);
        check("image: picture over title, centred, gap between",
              std::abs(p.thumb.cx() - box.cx()) < 1e-9 &&
              std::abs((p.title_cy - text.h / 2) - (p.thumb.y + p.thumb.h + cv::kThumbGap)) < 1e-9 &&
              std::abs((p.thumb.y + (p.title_cy + text.h / 2)) / 2 - box.cy()) < 1e-9,
              num(p.thumb.y) + " " + num(p.title_cy));
        const auto q = cv::block_parts(box, text, std::nullopt);
        check("image: no picture -> the title on the centre line", q.title_cy == box.cy() && q.thumb.w == 0, "");
        const auto wide = cv::block_for({40, 14}, m::Shape::Rounded, cv::Size{150, 60});
        check("image: a short title under a wide picture -> the block is the picture's width + padding",
              wide.w == 150 + 32, sz(wide));
    }

    // ── the bundle: names, no overwrite ─────────────────────────────────────
    {
        const fs::path root = fresh("image");
        const fs::path a = root / "a.PNG", b = root / "b.png", a2 = root / "copy-of-a.png";
        put(a, "first picture");
        put(b, "second picture, other bytes");
        put(a2, "first picture");
        const fs::path bun = root / "Pics.noodle";
        const m::Uuid id = "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa";

        const auto r1 = m::io::import_image(bun, a, id);
        check("image: first import -> images/<uuid>.png", r1 && r1->path == "images/" + id + ".png",
              r1 ? r1->path : "nullopt");
        const auto r2 = m::io::import_image(bun, b, id);
        check("image: a second picture for the same idea gets <uuid>-2.png", r2 && r2->path == "images/" + id + "-2.png",
              r2 ? r2->path : "nullopt");
        check("image: ...and the first file is untouched", r1 && get(bun / r1->path) == "first picture", "");
        const auto r3 = m::io::import_image(bun, a2, id);
        check("image: the same bytes again reuse the file that has them", r3 && r1 && r3->path == r1->path,
              r3 ? r3->path : "nullopt");
        const auto r4 = m::io::import_image(bun, bun / r2->path, id);
        check("image: importing the bundle's own file is that file", r4 && r4->path == r2->path, r4 ? r4->path : "");
        check("image: a bad uuid or a missing file refuses",
              !m::io::import_image(bun, a, "nope") && !m::io::import_image(bun, root / "missing.png", id), "");

        check("image: is_image_name knows the picture types, any case",
              m::io::is_image_name("x.png") && m::io::is_image_name("X.JPEG") && m::io::is_image_name("a.b.webp") &&
              m::io::is_image_name("s.svg") && !m::io::is_image_name("notes.txt") && !m::io::is_image_name("png"), "");
        const auto u = m::io::unsaved_dir(1234);
        check("image: unsaved_dir is noodle/unsaved-<pid> under a cache", u.filename() == "unsaved-1234" &&
              u.parent_path().filename() == "noodle", u.string());

        // ── the round trip through the journal ───────────────────────────────
        m::Map map;
        m::MapJournal j{map};
        map.ids().seed(14);
        map.set_door([&j] { return j.open(); });
        vb::NewIdea ni;
        ni.title = "Sunset";
        const auto idea = vb::add_idea(j, map, ni);
        const fs::path stage = root / "unsaved";
        const auto p1 = m::io::import_image(stage, a, idea);
        vb::set_image(j, map, idea, p1);
        const auto p2 = m::io::import_image(stage, b, idea);
        vb::set_image(j, map, idea, p2);
        check("image: two pictures, two files, the idea shows the second",
              p1 && p2 && p1->path != p2->path && map.idea(idea)->image == p2, "");
        j.undo();
        check("image: undo -> the first picture, its file still holds it",
              map.idea(idea)->image == p1 && get(stage / p1->path) == "first picture", "");
        j.redo();
        check("image: redo -> the second again", map.idea(idea)->image == p2, "");

        const fs::path saved = root / "Sunset.noodle";
        const auto s = m::io::save(map, saved, stage);
        check("image: Save of an unsaved map copies its picture into the bundle",
              s.ok && get(saved / p2->path) == "second picture, other bytes", s.error);
        m::Map back;
        const auto l = m::io::load(back, saved);
        check("image: loads back with the picture, nothing missing",
              l.ok && l.missing_images.empty() && back.idea(idea) && back.idea(idea)->image == p2, l.error);
        vb::set_image(j, map, idea, std::nullopt);
        check("image: remove clears the reference (the file stays for undo)",
              !map.idea(idea)->image && fs::exists(saved / p2->path), "");
        j.undo();
        check("image: undo remove -> back", map.idea(idea)->image == p2, "");
        std::error_code ec;
        fs::remove_all(root, ec);
    }
}
