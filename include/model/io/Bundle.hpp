#pragma once
// model::io::Bundle -- the .noodle folder (R7.1):
//
//   MyMap.noodle/
//     map.json    the model (io/Json)
//     images/     images copied in on add, named <idea uuid>.<ext>
//     thumbs/     generated thumbnails; safe to delete, rebuilt on open (GTK side)
//
// GTK-free (std::filesystem only). Encode and decode in this one file.
#include "model/Map.hpp"
#include "model/io/Json.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace noodle::model::io {

namespace fs = std::filesystem;

inline constexpr const char* kBundleExt = ".noodle";
inline constexpr const char* kMapFile   = "map.json";
inline constexpr const char* kImagesDir = "images";
inline constexpr const char* kThumbsDir = "thumbs";

// A folder with a map.json in it.
bool is_bundle(const fs::path& dir);
// "Novel" -> "Novel.noodle"; a path already ending .noodle is left alone.
fs::path with_ext(const fs::path& p);
// Now, as ISO 8601 UTC ("2026-11-29T01:15:29Z").
std::string now_iso();

struct SaveResult {
    bool        ok = false;
    std::string error;
};
// Write the bundle at `dir` (created if needed). meta.modified is stamped, and
// meta.created too if it is empty. map.json is written to map.json.tmp first
// and renamed over, so a crash never leaves a half-written map.
// `from` is where the map's images live now (the old bundle on Save As, the
// staging folder of an unsaved map); referenced images are copied from there.
// Nothing in images/ is ever deleted: undo may still point at it.
SaveResult save(Map& m, const fs::path& dir, const fs::path& from = {});

struct BundleLoad {
    bool                     ok = false;
    std::string              error;
    std::vector<std::string> missing_images;   // referenced but not on disk (kept, reported)
};
BundleLoad load(Map& m, const fs::path& dir);

// Copy `src` into dir/images/ as <idea>.<ext> (ext lowercased; overwrites).
// Returns the bundle-relative ref to hand to verbs::set_image, nullopt on
// failure. Not a step: the file copy is not undone, the reference is.
std::optional<ImageRef> import_image(const fs::path& dir, const fs::path& src, const Uuid& idea);

}  // namespace noodle::model::io
