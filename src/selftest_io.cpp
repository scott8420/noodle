// selftest_io -- s012 (M8): import and export, headless. Called from
// noodle_selftest's main().
//
//   * round trips: the HSV example through CSV and OPML comes back the same
//     map (ids, titles, notes, kinds, shapes, colours, containers, threads and
//     weights); through Markdown, the same titles, notes and outline;
//   * foreign files: a spreadsheet with a parent column, a bare list, an
//     outliner's OPML, a Markdown page of headings and lists -- kinds guessed
//     from the focus, several top items joined to a root;
//   * the funnel's rules: references by id then title, ids kept or minted,
//     containers (and the ones refused), threads deduplicated / clamped /
//     dropped with a warning, every result valid;
//   * an import is a load, never a step; a bad file leaves an empty map;
//   * the file plumbing: format by extension, write then read back.

#include "model/Examples.hpp"
#include "model/Map.hpp"
#include "model/io/Interchange.hpp"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unistd.h>

namespace m  = noodle::model;
namespace io = noodle::model::io;

namespace {

using Check = std::function<void(const std::string&, bool, const std::string&)>;

// A map's ideas and threads as text, ignoring order and thread ids.
std::string picture(const m::Map& map, bool with_ids = true) {
    std::map<std::string, std::string> ideas;
    std::map<m::Uuid, std::string> name;
    for (const auto* i : map.ideas()) name[i->id] = i->title;
    for (const auto* i : map.ideas()) {
        std::string s = std::string(m::kind_name(i->kind)) + (i->kind_auto ? "*" : "") + "|" +
                        std::string(m::shape_name(i->shape)) + "|" + (i->colour ? io::colour_hex(*i->colour) : "-") +
                        "|" + i->notes + "|in:" + (i->container.empty() ? "" : name[i->container]);
        ideas[(with_ids ? i->id + ":" : "") + i->title] = s;
    }
    std::set<std::string> threads;
    for (const auto* t : map.threads()) {
        auto a = name[t->a], b = name[t->b];
        if (b < a) std::swap(a, b);
        threads.insert(a + "~" + b + "@" + std::to_string(t->weight));
    }
    std::string out;
    for (const auto& [k, v] : ideas) out += k + "=" + v + "\n";
    for (const auto& t : threads) out += t + "\n";
    return out;
}

// The outline as "depth:title" lines.
std::string outline(const m::Map& map) {
    std::string s;
    for (const auto& r : io::outline_rows(map)) s += std::to_string(r.depth) + ":" + r.idea->title + "\n";
    return s;
}

const m::Idea* by_title(const m::Map& map, const std::string& t) {
    for (const auto* i : map.ideas()) if (i->title == t) return i;
    return nullptr;
}

bool joined(const m::Map& map, const std::string& a, const std::string& b) {
    const auto* x = by_title(map, a);
    const auto* y = by_title(map, b);
    return x && y && map.thread_between(x->id, y->id);
}

}  // namespace

void io_selftest(const Check& check) {
    m::Map hsv;
    m::examples::build_hsv(hsv);

    // ── outline_rows: every idea once ───────────────────────────────────────
    {
        const auto rows = io::outline_rows(hsv);
        std::set<m::Uuid> ids;
        for (const auto& r : rows) ids.insert(r.idea->id);
        check("io: outline rows -- every idea exactly once", rows.size() == hsv.idea_count() && ids.size() == rows.size(),
              std::to_string(rows.size()) + " rows, " + std::to_string(hsv.idea_count()) + " ideas");
        check("io: outline rows -- the focus is the first row", !rows.empty() && rows[0].idea->id == hsv.focus() && rows[0].depth == 0, "");
    }

    // ── CSV round trip ──────────────────────────────────────────────────────
    {
        const std::string csv = io::to_csv(hsv);
        check("io: csv -- a header and one row per idea",
              csv.rfind("id,title,kind,kind_auto,shape,colour,container,notes,threads\n", 0) == 0, csv.substr(0, 80));
        m::Map back;
        const auto r = io::import_text(back, io::Format::Csv, csv, "HSV");
        check("io: csv round trip -- imports", r.ok, r.error);
        check("io: csv round trip -- the same map (ids, kinds, shapes, colours, notes, containers, threads)",
              picture(back) == picture(hsv), "");
        check("io: csv round trip -- valid, titled from the file name", back.validate().empty() && back.title() == "HSV",
              back.validate() + " / " + back.title());
        check("io: csv round trip -- no warnings", r.warnings.empty(), r.warnings.empty() ? "" : r.warnings[0]);
    }

    // ── OPML round trip ─────────────────────────────────────────────────────
    {
        const std::string opml = io::to_opml(hsv);
        check("io: opml -- declares the noodle namespace", opml.find("xmlns:noodle=") != std::string::npos, "");
        m::Map back;
        const auto r = io::import_text(back, io::Format::Opml, opml, "x");
        check("io: opml round trip -- imports", r.ok, r.error);
        check("io: opml round trip -- the same map", picture(back) == picture(hsv), "");
        check("io: opml round trip -- the same title, focus and outline",
              back.title() == hsv.title() && back.focus() == hsv.focus() && outline(back) == outline(hsv), back.title());
        check("io: opml round trip -- no root added (a Noodle file)", back.idea_count() == hsv.idea_count(), "");
    }

    // ── Markdown round trip ─────────────────────────────────────────────────
    {
        const std::string md = io::to_markdown(hsv);
        check("io: markdown -- the title is the one heading", md.rfind("# " + hsv.title() + "\n", 0) == 0, md.substr(0, 40));
        m::Map back;
        const auto r = io::import_text(back, io::Format::Markdown, md, "x");
        check("io: markdown round trip -- imports", r.ok, r.error);
        check("io: markdown round trip -- the same title and outline", back.title() == hsv.title() && outline(back) == outline(hsv),
              outline(back).substr(0, 200));
        bool notes = true;
        for (const auto* i : hsv.ideas())
            if (const auto* j = by_title(back, i->title); !j || j->notes != i->notes) notes = false;
        check("io: markdown round trip -- every idea's notes", notes, "");
    }

    // ── CSV: quoting ────────────────────────────────────────────────────────
    {
        m::Map a;
        const std::string src = "id,title,notes\n"
                                "1,\"Commas, and \"\"quotes\"\"\",\"two\nlines\"\n"
                                "2, Plain ,\n";
        const auto r = io::import_text(a, io::Format::Csv, src);
        const auto* i = by_title(a, "Commas, and \"quotes\"");
        check("io: csv -- quoted cells (commas, quotes, newlines)", r.ok && i && i->notes == "two\nlines" && by_title(a, "Plain"),
              r.error);
        m::Map b;
        io::import_text(b, io::Format::Csv, io::to_csv(a));
        check("io: csv -- quoting survives a second trip", picture(b) == picture(a), "");
    }

    // ── CSV: a spreadsheet from elsewhere ───────────────────────────────────
    {
        m::Map a;
        const std::string src = "\xEF\xBB\xBFName;Parent;Description\n"
                                "Novel;;the book\n"
                                "Plot;Novel;\n"
                                "Act one;Plot;\n"
                                "Cast;Novel;who\n"
                                ";;\n";
        const auto r = io::import_text(a, io::Format::Csv, src, "Book");
        check("io: csv foreign -- semicolons, a BOM, a parent column", r.ok && a.idea_count() == 4 && a.thread_count() == 3, r.error);
        const auto* novel = by_title(a, "Novel");
        check("io: csv foreign -- the first idea is the focus, a Core", novel && a.focus() == novel->id && novel->kind == m::Kind::Core,
              "");
        check("io: csv foreign -- one hop out Part, two Embellishment, all guessed",
              by_title(a, "Plot")->kind == m::Kind::Part && by_title(a, "Act one")->kind == m::Kind::Embellishment &&
                  by_title(a, "Cast")->kind_auto && novel->notes == "the book",
              "");
    }
    {
        m::Map a;
        const auto r = io::import_text(a, io::Format::Csv, "Milk\nEggs\nFlour, plain\n");
        check("io: csv -- no header: one idea per row, the first a Core, the rest Parts",
              r.ok && a.idea_count() == 3 && by_title(a, "Milk")->kind == m::Kind::Core && by_title(a, "Eggs")->kind == m::Kind::Part,
              r.error + " " + std::to_string(a.idea_count()));
        check("io: csv -- no header: column 2 is the notes", by_title(a, "Flour") && by_title(a, "Flour")->notes == " plain", "");
    }

    // ── the funnel's rules ──────────────────────────────────────────────────
    {
        m::Map a;
        const std::string keep = "0b3a2f8e-4c1d-4e2a-9b7c-1d2e3f4a5b6c";
        const std::string src = "id,title,kind,container,threads\n" +
                                keep + ",Hub,core,,Spoke:2.5;Box;Nowhere;Hub\n"
                                "s,Spoke,,,Hub:9\n"
                                "b,Box,,,\n"
                                "c,In the box,,b,\n"
                                "d,Odd,part,,\n"
                                "e,Wrong,,d,\n"
                                "f,Loop A,,g,\n"
                                "g,Loop B,,f,\n"
                                "h,Heavy,,,Hub:1000\n"
                                "s,Dup id,,,\n";
        const auto r = io::import_text(a, io::Format::Csv, src);
        check("io: funnel -- imports, valid", r.ok && a.validate().empty(), r.error + a.validate());
        check("io: funnel -- a valid uuid id is kept", a.idea(keep) && a.idea(keep)->title == "Hub", "");
        check("io: funnel -- refs by id and by title; the first thread of a pair wins",
              joined(a, "Hub", "Spoke") && a.thread_between(keep, by_title(a, "Spoke")->id)->weight == 2.5, "");
        check("io: funnel -- a named container becomes a Container and holds its member",
              by_title(a, "Box")->kind == m::Kind::Container && by_title(a, "In the box")->container == by_title(a, "Box")->id, "");
        check("io: funnel -- inside a non-container: refused, top level", by_title(a, "Wrong")->container.empty() &&
              by_title(a, "Odd")->kind == m::Kind::Part, "");
        check("io: funnel -- a containment loop is broken", by_title(a, "Loop A")->container.empty() ||
              by_title(a, "Loop B")->container.empty(), "");
        check("io: funnel -- weight clamped", a.thread_between(keep, by_title(a, "Heavy")->id) &&
              a.thread_between(keep, by_title(a, "Heavy")->id)->weight == m::kMaxWeight, "");
        check("io: funnel -- no thread to itself", !a.thread_between(keep, keep), "");
        check("io: funnel -- a duplicate id gets its own idea", by_title(a, "Dup id") && by_title(a, "Dup id")->id != by_title(a, "Spoke")->id,
              "");
        std::string all;
        for (const auto& w : r.warnings) all += w + " | ";
        check("io: funnel -- warnings say what was dropped",
              all.find("Nowhere") != std::string::npos && all.find("not a container") != std::string::npos &&
                  all.find("inside itself") != std::string::npos && all.find("share the id") != std::string::npos,
              all);
    }

    // ── an import is a load, not a step; a bad file leaves an empty map ────
    {
        m::Map a;
        a.set_door([] { return false; });   // any put outside Loading is a stray
        io::import_text(a, io::Format::Opml, io::to_opml(hsv));
        check("io: an import is a load (no stray writes)", a.strays() == 0 && a.idea_count() == hsv.idea_count(),
              std::to_string(a.strays()));
        const auto r = io::import_text(a, io::Format::Opml, "<opml><body><outline text='x'></body></opml>");
        check("io: a broken file -> refused, the map left empty", !r.ok && a.idea_count() == 0 && !r.error.empty(), r.error);
        const auto r2 = io::import_text(a, io::Format::Csv, "");
        check("io: an empty file -> refused", !r2.ok && a.empty(), r2.error);
    }

    // ── OPML from another outliner ──────────────────────────────────────────
    {
        m::Map a;
        const std::string src =
            "<?xml version=\"1.0\"?>\n<!-- made elsewhere -->\n"
            "<opml version=\"2.0\"><head><title>Trip &amp; plans</title></head><body>\n"
            "  <outline text=\"Caf&#233; list\" _note=\"near the&#10;station\">\n"
            "    <outline text=\"Espresso\"/>\n"
            "  </outline>\n"
            "  <outline title=\"Museums\"><outline text='Art'><outline text=\"Modern\"/></outline></outline>\n"
            "</body></opml>\n";
        const auto r = io::import_text(a, io::Format::Opml, src, "file");
        check("io: opml foreign -- imports, entities decoded", r.ok && by_title(a, "Caf\xC3\xA9 list") &&
              by_title(a, "Caf\xC3\xA9 list")->notes == "near the\nstation" && a.title() == "Trip & plans", r.error);
        const auto* root = by_title(a, "Trip & plans");
        check("io: opml foreign -- two tops joined to a root named after the title, the focus",
              root && a.focus() == root->id && joined(a, "Trip & plans", "Museums") && joined(a, "Trip & plans", "Caf\xC3\xA9 list"),
              "");
        check("io: opml foreign -- children threaded, kinds from the root",
              joined(a, "Art", "Modern") && by_title(a, "Museums")->kind == m::Kind::Part &&
                  by_title(a, "Modern")->kind == m::Kind::Embellishment && by_title(a, "Museums")->title == "Museums",
              "");
    }

    // ── Markdown from elsewhere ─────────────────────────────────────────────
    {
        m::Map a;
        const std::string src =
            "Some preamble.\n\n"
            "# Garden\n\n"
            "## Beds\n"
            "Raised, cedar.\n\n"
            "More about beds.\n"
            "* Tomatoes\n"
            "    1. Roma\n"
            "    2) [x] Cherry\n"
            "* Herbs\n"
            "  > basil, thyme\n"
            "## Tools\n"
            "- Spade\n"
            "---\n";
        const auto r = io::import_text(a, io::Format::Markdown, src, "file");
        check("io: markdown foreign -- the one # heading is the title", r.ok && a.title() == "Garden" && a.idea_count() == 8,
              r.error);
        check("io: markdown foreign -- headings nest, lists nest under them, numbered and task items",
              joined(a, "Beds", "Tomatoes") && joined(a, "Tomatoes", "Roma") && joined(a, "Tomatoes", "Cherry") &&
                  joined(a, "Beds", "Herbs") && joined(a, "Tools", "Spade"),
              outline(a));
        check("io: markdown foreign -- paragraphs and quotes are notes",
              by_title(a, "Beds")->notes == "Raised, cedar.\n\nMore about beds." && by_title(a, "Herbs")->notes == "basil, thyme",
              by_title(a, "Beds")->notes);
        check("io: markdown foreign -- two top headings joined to a root \"Garden\", the focus",
              by_title(a, "Garden") == nullptr ? false : a.focus() == by_title(a, "Garden")->id, "");
        check("io: markdown foreign -- the preamble is reported", !r.warnings.empty(), "");
    }

    // ── files ───────────────────────────────────────────────────────────────
    {
        check("io: format by extension",
              io::format_of("a.CSV") == io::Format::Csv && io::format_of("b.opml") == io::Format::Opml &&
                  io::format_of("c.md") == io::Format::Markdown && !io::format_of("d.noodle"),
              "");
        const auto dir = std::filesystem::temp_directory_path() / ("noodle_io_" + std::to_string(::getpid()));
        std::filesystem::create_directories(dir);
        const auto f = dir / "HSV.opml";
        std::string err;
        const bool w = io::write_file(f, io::to_opml(hsv), &err);
        m::Map a;
        const auto r = io::import_file(a, f);
        check("io: write a file, import it back", w && r.ok && picture(a) == picture(hsv) &&
              !std::filesystem::exists(dir / "HSV.opml.tmp"), err + r.error);
        const auto bad = io::import_file(a, dir / "x.pdf");
        check("io: an unknown extension is refused with a reason", !bad.ok && bad.error.find(".pdf") != std::string::npos, bad.error);
        std::filesystem::remove_all(dir);
    }
}
