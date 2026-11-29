// noodlefmt_test -- the library on its own, no Noodle: read / write / the
// rules / the bundle / the outline. (Noodle's own selftest also holds the
// library to Noodle's model: same bytes out, same outline.)
#include "noodlefmt/noodlefmt.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>

namespace nf = noodlefmt;

namespace {
int g_pass = 0, g_fail = 0;
void check(const std::string& name, bool ok, const std::string& detail = "") {
    (ok ? g_pass : g_fail)++;
    std::cout << (ok ? "  PASS  " : "  FAIL  ") << name;
    if (!ok && !detail.empty()) std::cout << "  (" << detail << ")";
    std::cout << "\n";
}

std::string id(int n) {   // a valid v4 uuid per n
    char buf[40];
    std::snprintf(buf, sizeof buf, "00000000-0000-4000-8000-%012d", n);
    return buf;
}

nf::Idea idea(int n, nf::Kind k, const std::string& title, const std::string& in = "") {
    nf::Idea i;
    i.id = id(n);
    i.kind = k;
    i.shape = nf::default_shape(k);
    i.title = title;
    i.container = in;
    return i;
}
nf::Thread thread(int n, int a, int b, double w = 1) { return {id(n), id(a), id(b), w}; }

// Sun -- Mercury, Venus, Earth (in "Inner"); Earth -- Moon; Comet alone.
nf::Map solar() {
    nf::Map m;
    m.meta.title = "Solar";
    m.ideas = {idea(1, nf::Kind::Core, "Sun"), idea(2, nf::Kind::Container, "Inner"),
               idea(3, nf::Kind::Part, "Mercury", id(2)), idea(4, nf::Kind::Part, "Venus", id(2)),
               idea(5, nf::Kind::Part, "Earth", id(2)), idea(6, nf::Kind::Embellishment, "Moon"),
               idea(7, nf::Kind::Part, "Comet")};
    m.ideas[4].notes = "Home \xe2\x80\x94 \"blue\"\nline two";
    m.ideas[4].colour = nf::Colour{10, 20, 30, 255};
    m.threads = {thread(101, 1, 3), thread(102, 1, 4, 2), thread(103, 1, 5), thread(104, 5, 6), thread(105, 3, 4)};
    m.focus = id(1);
    nf::View v;
    v.pins[id(1)] = {1, 2, 0};
    m.views["canvas"] = v;
    nf::View s;
    s.camera = nf::Camera{{0, 0, 0}, 0.5, -0.2, 12};
    s.hidden = std::vector<nf::Kind>{nf::Kind::Embellishment};
    m.views["sphere"] = s;
    return m;
}

std::string titles(const std::vector<nf::Row>& rows) {
    std::string s;
    for (const auto& r : rows) {
        s += std::string(std::size_t(r.depth) * 2, ' ') + r.idea->title + (r.reached ? "" : "?") + (r.member ? "@" : "") + "\n";
    }
    return s;
}
}  // namespace

int main() {
    std::cout << "noodlefmt " << nf::kVersion << "\n";

    // values
    check("names round trip", nf::kind_from(nf::name(nf::Kind::Embellishment)) == nf::Kind::Embellishment &&
                                  nf::shape_from(nf::name(nf::Shape::Sphere)) == nf::Shape::Sphere &&
                                  !nf::kind_from("idea"));
    check("colour hex both ways", nf::to_hex({255, 0, 16, 128}) == "#ff001080" &&
                                      nf::colour_from("#FF0010") == nf::Colour{255, 0, 16, 255} &&
                                      !nf::colour_from("red"));
    check("ids: v4 only", nf::valid_id(id(1)) && !nf::valid_id("00000000-0000-1000-8000-000000000001") &&
                              !nf::valid_id("not-an-id"));

    // write -> parse -> equal
    const nf::Map m = solar();
    check("solar keeps the rules", bool(nf::check(m)), nf::check(m).error);
    const std::string text = nf::write(m);
    nf::Map back;
    const auto r = nf::parse(text, back);
    check("parse what write wrote", bool(r), r.error);
    check("round trip is the same map", back == m);
    check("write is stable", nf::write(back) == text);
    check("user text kept as UTF-8", text.find("Home \xe2\x80\x94 \\\"blue\\\"\\nline two") != std::string::npos);

    // refusals
    nf::Map junk;
    check("not JSON refused", !nf::parse("{nope", junk) && junk.ideas.empty());
    check("not a noodle refused", nf::parse(R"({"format":"other","version":1,"ideas":[],"threads":[]})", junk).error ==
                                      "not a Noodle map");
    check("newer version refused",
          nf::parse(R"({"format":"noodle","version":99,"ideas":[],"threads":[]})", junk).error.find("newer") != std::string::npos);
    check("unknown kind refused",
          !nf::parse(R"({"format":"noodle","version":1,"ideas":[{"id":")" + id(1) + R"(","kind":"blob"}],"threads":[]})", junk));
    check("duplicate idea refused",
          !nf::parse(R"({"format":"noodle","version":1,"ideas":[{"id":")" + id(1) + R"("},{"id":")" + id(1) +
                         R"("}],"threads":[]})", junk));
    check("minimal map reads", bool(nf::parse(R"({"format":"noodle","version":1,"ideas":[],"threads":[]})", junk)));

    // the rules
    nf::Map bad = m;
    bad.ideas[2].container = id(1);   // Sun is not a container
    check("container must be a container", !nf::check(bad));
    bad = m;
    bad.threads.push_back(thread(106, 3, 1));
    check("one thread per pair", !nf::check(bad));
    bad = m;
    bad.threads[0].weight = 0;
    check("weight in range", !nf::check(bad));
    bad = m;
    bad.ideas[1].container = id(2);
    check("container loop refused", !nf::check(bad));
    bad = m;
    bad.focus = id(99);
    check("focus must be there", !nf::check(bad));

    // the bundle
    const auto dir = std::filesystem::temp_directory_path() / ("noodlefmt_test_" + std::to_string(::getpid())) / "Solar.noodle";
    check("write_bundle", bool(nf::write_bundle(dir, m)));
    check("is_bundle", nf::is_bundle(dir) && !nf::is_bundle(dir.parent_path()));
    nf::Map disk;
    check("read_bundle (folder)", bool(nf::read_bundle(dir, disk)) && disk == m);
    check("read_bundle (map.json)", bool(nf::read_bundle(dir / nf::kMapFile, disk)) && disk == m);
    nf::Idea pic = m.ideas[0];
    pic.image = "images/" + pic.id + ".png";
    check("image_path", nf::image_path(dir, pic) == dir / "images" / (pic.id + ".png") &&
                            nf::image_path(dir, m.ideas[1]).empty());
    std::filesystem::remove_all(dir.parent_path());
    check("read_bundle of nothing says why", !nf::read_bundle(dir, disk));

    // the outline
    const auto rows = nf::outline(m);
    const std::string got = titles(rows);
    // Sun's threads into Inner lift to Sun -- Inner, Earth -- Moon to Inner --
    // Moon. Inside Inner: Mercury -- Venus (Mercury leads: most threaded,
    // first), Earth alone there (another cluster, unreached).
    check("outline from the focus",
          got == "Sun\n  Inner\n    Mercury@\n      Venus\n    Earth?@\n    Moon\nComet?\n", got);
    const auto rows2 = nf::outline(m, id(7));
    check("outline from another focus", !rows2.empty() && rows2.front().idea->title == "Comet" && rows2.front().reached &&
                                            rows2.back().reached == false);
    const auto rows3 = nf::outline(m, {}, {nf::Kind::Container});
    std::string g3 = titles(rows3);
    check("a hidden container's members move up", g3.find("Inner") == std::string::npos && g3.find("\n  Mercury\n") != std::string::npos, g3);
    check("every idea once", rows.size() == m.ideas.size());

    std::cout << "\n" << g_pass << " pass / " << g_fail << " fail\n";
    return g_fail ? 1 : 0;
}
