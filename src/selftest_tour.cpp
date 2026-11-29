// selftest_tour -- s013 (M9): the fly-through, headless. Called from
// noodle_selftest's main().
//
//   * the path: starts on the overview, ends round it; the focus is the first
//     stop, then the nearest ideas, no embellishments, at most max_stops; at
//     each stop the camera looks at the idea from outside the map, close;
//     no jumps between frames (or between legs); pitch in range; the same
//     map gives the same path; nothing to visit -> one full turn;
//   * the recorder: frames through a child's stdin arrive byte for byte; a
//     child that fails says so; one that dies mid-way doesn't take Noodle
//     with it; cancel; the encoder pick and ffmpeg's arguments.

#include "core/Recorder.hpp"
#include "model/Examples.hpp"
#include "model/Map.hpp"
#include "model/SpaceGeom.hpp"
#include "model/SpaceTour.hpp"
#include "model/Verbs.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <string>
#include <unistd.h>

namespace m  = noodle::model;
namespace sp = noodle::model::space;
namespace vb = noodle::model::verbs;
namespace core = noodle::core;

using Check = std::function<void(const std::string&, bool, const std::string&)>;

namespace {

sp::Size block(const m::Idea& i) { return i.kind == m::Kind::Core ? sp::Size{1.2, 1.2} : sp::Size{1.4, 0.5}; }

double dist(const m::Vec3& a, const m::Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }
std::string num(double v) { return std::to_string(v); }

m::Camera overview(const sp::Scene& s) {
    m::Camera c;
    c.yaw = 0.35;
    c.pitch = 0.22;
    c.distance = sp::fit_distance(s.radius, 0.785398, 16.0 / 9);
    return c;
}

}  // namespace

void tour_selftest(const Check& check) {
    // ── the path, on the HSV example ────────────────────────────────────────
    {
        m::Map map;
        m::examples::build_hsv(map);
        const auto s = sp::arrange(map, sp::Mode::Sphere, block);
        const m::Camera ov = overview(s);
        const sp::Tour t = sp::tour(map, s, sp::Mode::Sphere, ov);
        check("tour: has stops and a length", t.stops.size() >= 2 && t.seconds > 10, num(t.seconds));
        check("tour: at most kTourStops stops", int(t.stops.size()) <= sp::kTourStops, num(t.stops.size()));
        check("tour: the focus first", !t.stops.empty() && t.stops.front() == s.focus, "");
        bool no_emb = true, unique = true;
        for (std::size_t k = 0; k < t.stops.size(); ++k) {
            if (map.idea(t.stops[k])->kind == m::Kind::Embellishment) no_emb = false;
            if (std::count(t.stops.begin(), t.stops.end(), t.stops[k]) != 1) unique = false;
        }
        check("tour: no embellishments, each stop once", no_emb && unique, "");
        check("tour: starts on the overview", t.at(0) == ov, "");
        const m::Camera end = t.at(t.seconds);
        check("tour: ends round the overview (same target and distance)",
              dist(end.target, ov.target) < 1e-9 && std::fabs(end.distance - ov.distance) < 1e-9 &&
                  std::fabs(end.pitch - ov.pitch) < 1e-9, "");
        check("tour: ... half a turn on", std::fabs(std::remainder(end.yaw - ov.yaw - M_PI, 2 * M_PI)) < 1e-9, num(end.yaw));
        check("tour: frames = ceil(seconds * 30)", t.frames() == int(std::ceil(t.seconds * 30 - 1e-9)) && t.frames(1) >= 1, "");

        // Every frame near the last: no jumps (eye moves at most a fraction of
        // the map a frame), pitch in range.
        double worst = 0, worst_t = 0;
        bool pitch_ok = true;
        m::Vec3 last = sp::eye(t.at(0));
        for (int f = 1; f <= t.frames(); ++f) {
            const m::Camera c = t.at(f / 30.0);
            const m::Vec3 e = sp::eye(c);
            const double step = dist(e, last);
            if (step > worst) { worst = step; worst_t = f / 30.0; }
            last = e;
            pitch_ok = pitch_ok && std::fabs(c.pitch) <= sp::kMaxPitch + 1e-12;
        }
        check("tour: no jumps between frames", worst < ov.distance * 0.12, num(worst) + " at " + num(worst_t) + "s");
        check("tour: pitch always in range", pitch_ok, "");
        bool joined = true;
        for (std::size_t k = 1; k < t.legs.size(); ++k) {
            const double at = t.legs[k].start;
            joined = joined && dist(sp::eye(t.at(at - 1e-7)), sp::eye(t.at(at + 1e-7))) < 1e-3;
        }
        check("tour: each leg starts where the last ended", joined, "");

        // At each stop's hold: the camera targets it and it is in front, close.
        bool held = true;
        std::size_t stop = 0;
        for (const auto& l : t.legs) {
            if (l.kind != sp::Leg::Kind::Hold || l.start == 0) continue;
            if (stop >= t.stops.size()) break;
            const m::Camera c = t.at(l.start + l.seconds / 2);
            const auto& b = s.blocks.at(t.stops[stop++]);
            const auto basis = sp::basis(c);
            const m::Vec3 e = sp::eye(c);
            const m::Vec3 to{b.at.x - e.x, b.at.y - e.y, b.at.z - e.z};
            const double ahead = to.x * basis.forward.x + to.y * basis.forward.y + to.z * basis.forward.z;
            held = held && dist(c.target, b.at) < 1e-9 && ahead > 0 && c.distance < ov.distance;
        }
        check("tour: each hold looks at its stop, closer than the overview", held && stop == t.stops.size(), num(stop));
        // A stop off-centre is seen from outside: the eye farther from the
        // centre than the idea.
        bool outside = true;
        for (std::size_t k = 1; k < t.stops.size(); ++k) {
            const auto& b = s.blocks.at(t.stops[k]);
            const m::Camera c = sp::stop_camera(b, ov.target, ov, {});
            outside = outside && dist(sp::eye(c), ov.target) > dist(b.at, ov.target);
        }
        check("tour: stops seen from outside the map", outside, "");

        const sp::Tour again = sp::tour(map, s, sp::Mode::Sphere, ov);
        bool same = again.stops == t.stops && again.seconds == t.seconds;
        for (int f = 0; f < 50 && same; ++f) same = again.at(f * 0.6) == t.at(f * 0.6);
        check("tour: the same map, the same path", same, "");

        sp::TourOptions few;
        few.max_stops = 3;
        check("tour: max_stops is kept", sp::tour(map, s, sp::Mode::Sphere, ov, few).stops.size() == 3, "");
        const auto rs = sp::arrange(map, sp::Mode::Rings, block);
        const sp::Tour rt = sp::tour(map, rs, sp::Mode::Rings, overview(rs));
        check("tour: Rings has a tour too", rt.stops.size() >= 2 && rt.stops.front() == rs.focus, "");
    }
    // ── nothing to visit ────────────────────────────────────────────────────
    {
        m::Map empty;
        const sp::Scene s0 = sp::arrange(empty, sp::Mode::Sphere, block);
        m::Camera ov;
        ov.distance = 8;
        const sp::Tour t = sp::tour(empty, s0, sp::Mode::Sphere, ov);
        check("tour: an empty map -> the overview and one full turn",
              t.stops.empty() && std::fabs(t.seconds - (sp::kTourIntro + sp::kTourAlone)) < 1e-9 &&
                  std::fabs(t.at(t.seconds).yaw - ov.yaw - 2 * M_PI) < 1e-9, num(t.seconds));
        check("tour: smooth is flat at both ends, 0 -> 1",
              sp::smooth(0) == 0 && sp::smooth(1) == 1 && std::fabs(sp::smooth(0.5) - 0.5) < 1e-12 &&
                  sp::smooth(0.01) < 0.001 && sp::smooth(-1) == 0 && sp::smooth(2) == 1, "");
    }

    // ── the recorder ────────────────────────────────────────────────────────
    {
        const std::string sh = core::find_program("sh");
        check("recorder: find_program finds sh, not nonsense", !sh.empty() && core::find_program("no-such-noodle-tool").empty(), sh);
        const auto dir = std::filesystem::temp_directory_path() / ("noodle_rec_" + std::to_string(::getpid()));
        std::filesystem::create_directories(dir);
        const std::string out = (dir / "frames.raw").string();
        core::Recorder r;
        std::string err;
        const bool started = r.start({sh, "-c", "cat > '" + out + "'"}, &err);
        check("recorder: starts a child", started && r.running(), err);
        bool pushed = true;
        for (int f = 0; f < 40; ++f) pushed = pushed && r.push(std::vector<unsigned char>(4096, (unsigned char)f));
        const bool done = r.finish(&err);
        check("recorder: every frame taken, the child ends well", pushed && done && r.written() == 40, err);
        std::error_code ec;
        check("recorder: byte for byte", std::filesystem::file_size(out, ec) == 40u * 4096u, "");

        core::Recorder bad;
        bad.start({sh, "-c", "echo 'Unknown encoder' >&2; exit 3"}, &err);
        bool gave_up = false;
        for (int f = 0; f < 200 && !gave_up; ++f) gave_up = !bad.push(std::vector<unsigned char>(65536, 1));
        std::string why;
        const bool ok = bad.finish(&why);
        check("recorder: a child that fails says why (and Noodle lives)", !ok && why.find("Unknown encoder") != std::string::npos, why);

        core::Recorder slow;
        slow.start({sh, "-c", "sleep 5"}, &err);
        for (int f = 0; f < int(core::Recorder::kQueue); ++f) slow.push(std::vector<unsigned char>(8, 0));
        slow.cancel();
        check("recorder: cancel stops it", !slow.running(), "");
        // Cancel while the writer is stuck mid-frame in a full pipe (the
        // child reads nothing): the s013 smoke run's crash -- the frame being
        // written was popped again after cancel had emptied the queue.
        core::Recorder stuck;
        stuck.start({sh, "-c", "sleep 5"}, &err);
        for (int f = 0; f < int(core::Recorder::kQueue) - 1; ++f) stuck.push(std::vector<unsigned char>(1 << 20, 7));
        stuck.cancel();
        check("recorder: cancel mid-write is clean", !stuck.running() && !stuck.busy(), "");
        {
            core::Recorder none;
            check("recorder: can't run what isn't there", !none.start({"/no/such/program"}, &err) && !none.running(), err);
        }
        std::filesystem::remove_all(dir);

        const std::string listing =
            " V....D libx264              libx264 H.264\n"
            " V....D libvpx               libvpx VP8 (codec vp8)\n"
            " V....D libvpx-vp9           libvpx VP9 (codec vp9)\n"
            " A....D libopus              libopus Opus\n";
        check("recorder: VP9 first", core::pick_encoder(listing) == "libvpx-vp9", "");
        check("recorder: VP8 when there is no VP9",
              core::pick_encoder(" V....D libvpx  libvpx VP8\n V..... libsvtav1  SVT\n") == "libvpx", "");
        check("recorder: none -> \"\"", core::pick_encoder(" V....D libx264  H.264\n A....D libvorbis x\n").empty(), "");
        core::VideoSpec v;
        v.width = 1281;
        v.height = 721;
        const auto a = core::ffmpeg_args("/usr/bin/ffmpeg", v, "/tmp/x.webm");
        const auto has = [&](const std::string& x) { return std::find(a.begin(), a.end(), x) != a.end(); };
        check("recorder: ffmpeg reads raw frames from stdin, flips, writes WebM",
              a.front() == "/usr/bin/ffmpeg" && has("rawvideo") && has("pipe:0") && has("vflip") && has("webm") &&
                  a.back() == "/tmp/x.webm" && has("libvpx-vp9"), "");
        check("recorder: sizes made even", has("1280x720"), "");
    }
}
