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
// s015: the file in every saved bundle that Files can double-click. A folder
// is always "a folder" to GNOME (inode/directory), so the bundle carries one
// small file of Noodle's own type (application/x-noodle-map, *.noodlemap);
// opening it opens the folder it sits in. Its text says what it is. Not part
// of the format: readers (noodlefmt, Folio) ignore it; a bundle without one
// still opens.
inline constexpr const char* kOpenerFile = "map.noodlemap";
const std::string& opener_text();

// A folder with a map.json in it.
bool is_bundle(const fs::path& dir);
// s015: what a path handed to Noodle (command line, Files, D-Bus Open) means:
// the bundle folder itself, or any file directly inside one (map.noodlemap,
// map.json) -> that folder. Anything else -> nullopt (the caller says why).
std::optional<fs::path> bundle_for(const fs::path& p);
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
// s015: map.noodlemap is written too when it is missing or stale (never
// fatal: a bundle that can't get one is still a whole map).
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

// Copy `src` into dir/images/ as <idea>.<ext> (ext lowercased). Returns the
// bundle-relative ref to hand to verbs::set_image, nullopt on failure. Not a
// step: the file copy is not undone, the reference is.
// s014: never overwrites. If <idea>.<ext> is already there with other bytes
// (a second picture for the same idea), the new one is <idea>-2.<ext>, -3 ...
// -- so undoing back to the first picture still finds the first picture. The
// same bytes again reuse the file that has them.
std::optional<ImageRef> import_image(const fs::path& dir, const fs::path& src, const Uuid& idea);

// s014: does the name look like a picture Noodle can show (png, jpg / jpeg,
// gif, webp, bmp, svg, tif / tiff; any case)? The file pickers and the
// drop target ask this; the image loader has the last word.
bool is_image_name(const fs::path& p);

// s014: where an UNSAVED map keeps the pictures added to it, until Save
// copies them into the bundle: $XDG_CACHE_HOME/noodle/unsaved-<pid> (else
// ~/.cache/..., else the temp dir). Not created here; import_image creates
// it on the first picture. The shell empties it when the map is replaced and
// at quit.
fs::path unsaved_dir(long pid);

}  // namespace noodle::model::io
