// selftest_open -- s015: opening a map from outside (the command line, Files,
// D-Bus Open), headless. Called from noodle_selftest's main().
//
//   * bundle_for: the folder, the folder with a trailing slash, a relative
//     path, map.noodlemap / map.json inside it -> the folder; a plain folder,
//     a missing path, a file outside a bundle, a file two levels down -> no;
//   * save writes map.noodlemap with its text, rewrites a stale one, and the
//     bundle still loads (Noodle's loader and noodlefmt's) with it there;
//   * the desktop entry, the MIME package and kOpenerFile agree (type, glob,
//     %F), so Files' double-click reaches App::on_open.

#include "model/Examples.hpp"
#include "model/Map.hpp"
#include "model/io/Bundle.hpp"
#include "model/io/Json.hpp"
#include "noodlefmt/noodlefmt.hpp"

#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <unistd.h>

namespace m  = noodle::model;
namespace fs = std::filesystem;

using Check = std::function<void(const std::string&, bool, const std::string&)>;

namespace {

fs::path fresh(const std::string& name) {
    const fs::path p = fs::temp_directory_path() / ("noodle_selftest_" + name);
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p;
}
std::string slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}
bool is(const std::optional<fs::path>& got, const fs::path& want) {
    std::error_code ec;
    return got && fs::equivalent(*got, want, ec);
}
std::string show(const std::optional<fs::path>& p) { return p ? p->string() : std::string("(none)"); }

}  // namespace

void open_selftest(const Check& check) {
    std::cout << "\n-- s015: open from outside --\n";

    const fs::path root = fresh("open");
    const fs::path bundle = root / "Novel.noodle";
    m::Map map;
    m::examples::build_hsv(map);
    const auto saved = m::io::save(map, bundle);
    check("open: save ok", saved.ok, saved.error);

    // ── the opener file ─────────────────────────────────────────────────────
    const fs::path opener = bundle / m::io::kOpenerFile;
    check("open: save writes map.noodlemap with its text",
          fs::is_regular_file(opener) && slurp(opener) == m::io::opener_text(), opener.string());
    std::ofstream(opener, std::ios::binary | std::ios::trunc) << "old";
    check("open: a second save rewrites a stale map.noodlemap",
          m::io::save(map, bundle).ok && slurp(opener) == m::io::opener_text(), slurp(opener));
    {
        m::Map back;
        const auto l = m::io::load(back, bundle);
        check("open: the bundle loads with map.noodlemap in it, same map",
              l.ok && m::io::to_json(back) == m::io::to_json(map), l.error);
        noodlefmt::Map nf;
        const auto r = noodlefmt::read_bundle(bundle, nf);
        check("open: noodlefmt reads it too (the opener is not part of the format)", r.ok, r.error);
    }
    {
        const fs::path old = root / "Old.noodle";
        fs::create_directories(old);
        std::ofstream(old / m::io::kMapFile, std::ios::binary) << m::io::to_json(map);
        m::Map back;
        check("open: a bundle without an opener (pre-s015) still opens",
              m::io::load(back, old).ok && is(m::io::bundle_for(old), old), "");
    }

    // ── bundle_for ──────────────────────────────────────────────────────────
    check("open: the folder itself", is(m::io::bundle_for(bundle), bundle), show(m::io::bundle_for(bundle)));
    check("open: the folder with a trailing slash",
          is(m::io::bundle_for(bundle.string() + "/"), bundle), show(m::io::bundle_for(bundle.string() + "/")));
    check("open: map.noodlemap -> its folder", is(m::io::bundle_for(opener), bundle), show(m::io::bundle_for(opener)));
    check("open: map.json -> its folder",
          is(m::io::bundle_for(bundle / m::io::kMapFile), bundle), show(m::io::bundle_for(bundle / m::io::kMapFile)));
    {
        std::error_code ec;
        const auto here = fs::current_path(ec);
        fs::current_path(root, ec);
        const auto rel = m::io::bundle_for("Novel.noodle");
        const auto rel2 = m::io::bundle_for("Novel.noodle/./map.noodlemap");
        fs::current_path(here, ec);
        check("open: a relative path (as typed in a terminal)", is(rel, bundle) && rel->is_absolute(), show(rel));
        check("open: a relative path to the opener, with ./ in it", is(rel2, bundle), show(rel2));
    }
    fs::create_directories(root / "Plain");
    std::ofstream(root / "Plain" / "notes.txt") << "x";
    check("open: a plain folder is not a map", !m::io::bundle_for(root / "Plain"), "");
    check("open: a file in a plain folder is not a map", !m::io::bundle_for(root / "Plain" / "notes.txt"), "");
    check("open: a missing path is not a map", !m::io::bundle_for(root / "Gone.noodle"), "");
    check("open: an empty path is not a map", !m::io::bundle_for(""), "");
    fs::create_directories(bundle / "images");
    std::ofstream(bundle / "images" / "x.png") << "x";
    check("open: a file two levels down (images/x.png) is not taken as the map",
          !m::io::bundle_for(bundle / "images" / "x.png"), "");

    // ── the desktop side agrees ─────────────────────────────────────────────
    {
        const fs::path data = fs::path(NOODLE_SOURCE_DIR) / "data";
        const std::string desktop = slurp(data / "io.github.scott8420.Noodle.desktop.in");
        const std::string mime = slurp(data / "io.github.scott8420.Noodle.mime.xml");
        const std::string ext = fs::path(m::io::kOpenerFile).extension().string();   // ".noodlemap"
        check("open: the desktop entry claims application/x-noodle-map",
              desktop.find("\nMimeType=application/x-noodle-map;") != std::string::npos, "");
        check("open: the desktop entry passes files (%F)", desktop.find(" %F") != std::string::npos, "");
        check("open: the MIME package defines that type",
              mime.find("type=\"application/x-noodle-map\"") != std::string::npos, "");
        check("open: the MIME glob matches kOpenerFile",
              mime.find("pattern=\"*" + ext + "\"") != std::string::npos, ext);
        const std::string inst = slurp(fs::path(NOODLE_SOURCE_DIR) / "install.sh");
        check("open: install.sh installs the MIME package and refreshes the database",
              inst.find("mime/packages") != std::string::npos &&
              inst.find("update-mime-database") != std::string::npos, "");
    }

    std::error_code ec;
    fs::remove_all(root, ec);
}
