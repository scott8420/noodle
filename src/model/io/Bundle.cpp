#include "model/io/Bundle.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <ctime>
#include <fstream>
#include <sstream>

namespace noodle::model::io {

bool is_bundle(const fs::path& dir) {
    std::error_code ec;
    return fs::is_directory(dir, ec) && fs::is_regular_file(dir / kMapFile, ec);
}

std::optional<fs::path> bundle_for(const fs::path& p) {
    if (p.empty()) return std::nullopt;
    std::error_code ec;
    fs::path abs = fs::absolute(p, ec);
    if (ec) abs = p;
    abs = abs.lexically_normal();
    if (!abs.has_filename()) abs = abs.parent_path();   // "Novel.noodle/" -> "Novel.noodle"
    if (is_bundle(abs)) return abs;
    if (fs::is_regular_file(abs, ec) && is_bundle(abs.parent_path())) return abs.parent_path();
    return std::nullopt;
}

const std::string& opener_text() {
    static const std::string text =
        "This folder is a Noodle map.\n"
        "Open this file (double-click it in Files) to open the map in Noodle.\n"
        "The map itself is map.json; pictures are in images/.\n";
    return text;
}

namespace {
// Best effort: a stale or missing opener is rewritten, an error is ignored.
void write_opener(const fs::path& dir) {
    const fs::path f = dir / kOpenerFile;
    {
        std::ifstream in(f, std::ios::binary);
        if (in) {
            std::ostringstream have;
            have << in.rdbuf();
            if (have.str() == opener_text()) return;
        }
    }
    std::ofstream out(f, std::ios::binary | std::ios::trunc);
    if (out) out << opener_text();
}
}  // namespace

fs::path with_ext(const fs::path& p) {
    if (p.extension() == kBundleExt) return p;
    fs::path out = p;
    out += kBundleExt;
    return out;
}

std::string now_iso() {
    const std::time_t t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm{};
    gmtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

SaveResult save(Map& m, const fs::path& dir, const fs::path& from) {
    std::error_code ec;
    fs::create_directories(dir / kImagesDir, ec);
    if (!ec) fs::create_directories(dir / kThumbsDir, ec);
    if (ec) return {false, "cannot create " + dir.string() + ": " + ec.message()};

    // Images first: if one cannot be copied the old map.json is still whole.
    if (!from.empty() && fs::weakly_canonical(from, ec) != fs::weakly_canonical(dir, ec)) {
        for (auto* i : m.ideas()) {
            if (!i->image) continue;
            const fs::path src = from / i->image->path, dst = dir / i->image->path;
            if (!fs::exists(src, ec)) continue;   // reported as missing on the next load
            fs::create_directories(dst.parent_path(), ec);
            fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
            if (ec) return {false, "cannot copy " + src.string() + ": " + ec.message()};
        }
    }

    if (m.meta().created.empty()) m.meta().created = now_iso();
    m.meta().modified = now_iso();
    const std::string text = to_json(m);

    const fs::path tmp = dir / (std::string(kMapFile) + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return {false, "cannot write " + tmp.string()};
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out) return {false, "write failed: " + tmp.string()};
    }
    fs::rename(tmp, dir / kMapFile, ec);
    if (ec) return {false, "cannot replace map.json: " + ec.message()};
    write_opener(dir);
    return {true, {}};
}

BundleLoad load(Map& m, const fs::path& dir) {
    BundleLoad r;
    std::ifstream in(dir / kMapFile, std::ios::binary);
    if (!in) {
        Map::Loading load(m);
        m.reset();
        r.error = "no map.json in " + dir.string();
        return r;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    const LoadResult j = from_json(m, ss.str());
    if (!j.ok) { r.error = j.error; return r; }
    std::error_code ec;
    for (auto* i : m.ideas())
        if (i->image && !fs::exists(dir / i->image->path, ec)) r.missing_images.push_back(i->image->path);
    r.ok = true;
    return r;
}

namespace {
bool same_bytes(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec) return false;
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    if (!fa || !fb) return false;
    char ba[8192], bb[8192];
    while (fa && fb) {
        fa.read(ba, sizeof ba);
        fb.read(bb, sizeof bb);
        if (fa.gcount() != fb.gcount() || std::memcmp(ba, bb, std::size_t(fa.gcount())) != 0) return false;
    }
    return !fa && !fb;
}
std::string lower_ext(const fs::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    return ext;
}
}  // namespace

std::optional<ImageRef> import_image(const fs::path& dir, const fs::path& src, const Uuid& idea) {
    if (!Ids::valid(idea)) return std::nullopt;
    std::error_code ec;
    if (!fs::is_regular_file(src, ec)) return std::nullopt;
    const std::string ext = lower_ext(src);
    fs::create_directories(dir / kImagesDir, ec);
    if (ec) return std::nullopt;
    for (int n = 1; n < 10000; ++n) {
        const std::string rel = std::string(kImagesDir) + "/" + idea + (n == 1 ? "" : "-" + std::to_string(n)) + ext;
        const fs::path dst = dir / rel;
        if (fs::exists(dst, ec)) {
            if (same_bytes(src, dst)) return ImageRef{rel};   // already here (or src IS this file)
            continue;
        }
        fs::copy_file(src, dst, fs::copy_options::none, ec);
        if (ec) return std::nullopt;
        return ImageRef{rel};
    }
    return std::nullopt;
}

bool is_image_name(const fs::path& p) {
    static const char* kExts[] = {".png", ".jpg", ".jpeg", ".gif", ".webp", ".bmp", ".svg", ".tif", ".tiff"};
    const std::string ext = lower_ext(p);
    for (const char* e : kExts)
        if (ext == e) return true;
    return false;
}

fs::path unsaved_dir(long pid) {
    fs::path base;
    if (const char* x = std::getenv("XDG_CACHE_HOME"); x && *x) base = x;
    else if (const char* h = std::getenv("HOME"); h && *h) base = fs::path(h) / ".cache";
    else {
        std::error_code ec;
        base = fs::temp_directory_path(ec);
    }
    return base / "noodle" / ("unsaved-" + std::to_string(pid));
}

}  // namespace noodle::model::io
