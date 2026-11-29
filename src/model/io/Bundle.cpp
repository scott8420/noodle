#include "model/io/Bundle.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <sstream>

namespace noodle::model::io {

bool is_bundle(const fs::path& dir) {
    std::error_code ec;
    return fs::is_directory(dir, ec) && fs::is_regular_file(dir / kMapFile, ec);
}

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

std::optional<ImageRef> import_image(const fs::path& dir, const fs::path& src, const Uuid& idea) {
    if (!Ids::valid(idea)) return std::nullopt;
    std::error_code ec;
    if (!fs::is_regular_file(src, ec)) return std::nullopt;
    std::string ext = src.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    const std::string rel = std::string(kImagesDir) + "/" + idea + ext;
    fs::create_directories(dir / kImagesDir, ec);
    if (ec) return std::nullopt;
    fs::copy_file(src, dir / rel, fs::copy_options::overwrite_existing, ec);
    if (ec) return std::nullopt;
    return ImageRef{rel};
}

}  // namespace noodle::model::io
