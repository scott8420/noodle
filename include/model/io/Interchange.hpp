#pragma once
// model::io::Interchange -- M8 (s012): the one funnel every import goes
// through, and the plumbing the import / export pumps share. GTK-free,
// selftested (src/selftest_io.cpp).
//
//   Csv.cpp       a spreadsheet of ideas      in + out
//   Opml.cpp      an outline (OPML 2.0)       in + out
//   Markdown.cpp  a nested list               in + out
//
// Each importer reads its text into a Draft -- ideas and threads that name
// each other by REFERENCE (a file's own id, or a title) -- and build() turns
// the Draft into a Map: ids minted or kept, references resolved, kinds that
// the file did not give guessed the way Noodle guesses them (R1.6), the focus
// chosen, the result validated. So the three readers do only reading, and the
// rules for "what a file makes" live once, here.
//
// An import makes a NEW map (a load, Map::Loading -- not a step, like Open);
// it never writes into the map you have open (docs/import-export.md #1).
//
// Exports read the map through model::outline -- the Outline view's reading
// from the focus -- with NO filter: a file holds the whole map (#4).
#include "model/Map.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace noodle::model::io {

// ── the Draft -- what a file says, before it is a map ──────────────────────
struct DraftIdea {
    std::string           ref;          // the file's name for it ("" = none: it can only be named by title)
    std::string           title;
    std::string           notes;
    std::optional<Kind>   kind;         // nullopt: guessed (kind_auto stays true)
    bool                  kind_auto = false;  // with `kind`: true = the file says it was guessed (Noodle's own files)
    std::optional<Shape>  shape;        // nullopt: the kind's default
    std::optional<Colour> colour;
    std::string           container;    // a reference ("" = top level)
};
struct DraftThread {
    std::string a, b;                   // references
    double      weight = 1;
};
struct Draft {
    std::string              title;     // the map's title ("" = the caller names it, e.g. from the file)
    std::vector<DraftIdea>   ideas;     // file order = creation order
    std::vector<DraftThread> threads;
    std::string              focus;     // a reference; "" = the first Core, else the first idea
    std::vector<std::string> warnings;  // what was skipped or changed, for the user
    // Outline files: their top-level items. With more than one and
    // join_tops, import_text() adds a root idea named after the map that
    // threads them together (docs/import-export.md #6).
    std::vector<std::string> tops;
    bool                     join_tops = false;
};

struct ImportResult {
    bool                     ok = false;
    std::string              error;     // why not ("" when ok)
    std::vector<std::string> warnings;  // it worked, but: (a dropped thread, an unknown kind ...)
};

// A Draft -> `m` (replaced wholly, Map::Loading; on failure `m` is left empty).
//   * references: a DraftIdea's `ref` first, then an exact title (the first
//     idea with it). A reference to nothing is dropped with a warning.
//   * ids: a ref that is a valid uuid and not yet taken is kept (a Noodle file
//     round-trips its ids); anything else gets a new uuid.
//   * containers: the named idea becomes a Container (if the file did not say
//     it is something else); a container that would hold itself is dropped.
//   * threads: one per pair (the first wins), none to itself, weight clamped.
//   * kinds the file did not give: Container if it holds anything, else by
//     hops from the focus -- 0 Core, 1 Part, 2+ Embellishment, unreached Part.
ImportResult build(Map& m, Draft d);

// ── the formats ────────────────────────────────────────────────────────────
enum class Format { Csv, Opml, Markdown };
// By extension (case-insensitive): .csv; .opml / .xml; .md / .markdown / .txt.
std::optional<Format> format_of(const std::filesystem::path& p);
const char* extension(Format f);   // ".csv", ".opml", ".md"

// Text -> Draft (the readers; each lives in its format's .cpp).
Draft csv_draft(const std::string& text);
Draft opml_draft(const std::string& text);
Draft markdown_draft(const std::string& text);

// Map -> text (the writers).
std::string to_csv(const Map& m);
std::string to_opml(const Map& m);
std::string to_markdown(const Map& m);

// Read `text` as `f` into `m`. The map's title: the file's, else `fallback`.
ImportResult import_text(Map& m, Format f, const std::string& text, const std::string& fallback = {});
// Read a file (format by extension). Title fallback: the file's stem.
ImportResult import_file(Map& m, const std::filesystem::path& p);

std::string export_text(const Map& m, Format f);

// ── file plumbing ──────────────────────────────────────────────────────────
// Whole file as bytes. nullopt (and `error` set) if it cannot be read.
std::optional<std::string> read_file(const std::filesystem::path& p, std::string* error = nullptr);
// Written to <p>.tmp, then renamed over p: never a half-written file.
bool write_file(const std::filesystem::path& p, const std::string& text, std::string* error = nullptr);

// ── small shared helpers (the pumps use them; the selftest checks them) ────
std::string trim(const std::string& s);
std::string lower(std::string s);
// "#rrggbb" / "#rrggbbaa" <-> Colour (the map.json spelling).
std::optional<Colour> colour_from_hex(const std::string& s);
std::string           colour_hex(const Colour& c);
// The shortest text that reads back as exactly `v` ("2.5", "0.1", "1e+20").
std::string number_text(double v);
// The outline export's shape: the map read from its focus with no filter.
// Every idea appears exactly once.
struct Row {
    const Idea* idea = nullptr;
    int         depth = 0;          // 0 = a root
    bool        member = false;     // a child because it is INSIDE its parent
    const Thread* edge = nullptr;   // the thread to its outline parent (null: a root or a member)
};
std::vector<Row> outline_rows(const Map& m);

}  // namespace noodle::model::io
