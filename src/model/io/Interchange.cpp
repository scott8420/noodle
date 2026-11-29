#include "model/io/Interchange.hpp"

#include "model/Outline.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

// model::io::Interchange -- the import funnel (Draft -> Map) and what the
// import / export pumps share. docs/import-export.md has the rules and the
// decision log.

namespace noodle::model::io {

namespace fs = std::filesystem;

// ── small helpers ───────────────────────────────────────────────────────────

std::string trim(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    const auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::optional<Colour> colour_from_hex(const std::string& s0) {
    const std::string s = trim(s0);
    if (s.size() != 7 && s.size() != 9) return std::nullopt;
    if (s[0] != '#') return std::nullopt;
    auto hex = [&](std::size_t at) -> int {
        int v = 0;
        for (std::size_t k = at; k < at + 2; ++k) {
            const char c = s[k];
            v *= 16;
            if (c >= '0' && c <= '9') v += c - '0';
            else if (c >= 'a' && c <= 'f') v += c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v += c - 'A' + 10;
            else return -1;
        }
        return v;
    };
    Colour c;
    const int r = hex(1), g = hex(3), b = hex(5), a = s.size() == 9 ? hex(7) : 255;
    if (r < 0 || g < 0 || b < 0 || a < 0) return std::nullopt;
    c.r = std::uint8_t(r); c.g = std::uint8_t(g); c.b = std::uint8_t(b); c.a = std::uint8_t(a);
    return c;
}

std::string colour_hex(const Colour& c) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x%02x", c.r, c.g, c.b, c.a);
    return buf;
}

std::string number_text(double v) {
    char buf[40];
    for (int prec = 6; prec <= 17; ++prec) {
        std::snprintf(buf, sizeof buf, "%.*g", prec, v);
        if (std::strtod(buf, nullptr) == v) break;
    }
    return buf;
}

// ── the formats ─────────────────────────────────────────────────────────────

std::optional<Format> format_of(const fs::path& p) {
    const std::string e = lower(p.extension().string());
    if (e == ".csv") return Format::Csv;
    if (e == ".opml" || e == ".xml") return Format::Opml;
    if (e == ".md" || e == ".markdown" || e == ".txt") return Format::Markdown;
    return std::nullopt;
}

const char* extension(Format f) {
    switch (f) {
        case Format::Csv:      return ".csv";
        case Format::Opml:     return ".opml";
        case Format::Markdown: return ".md";
    }
    return ".txt";
}

std::string export_text(const Map& m, Format f) {
    switch (f) {
        case Format::Csv:      return to_csv(m);
        case Format::Opml:     return to_opml(m);
        case Format::Markdown: return to_markdown(m);
    }
    return {};
}

ImportResult import_text(Map& m, Format f, const std::string& text, const std::string& fallback) {
    Draft d;
    switch (f) {
        case Format::Csv:      d = csv_draft(text); break;
        case Format::Opml:     d = opml_draft(text); break;
        case Format::Markdown: d = markdown_draft(text); break;
    }
    if (d.title.empty()) d.title = fallback;
    // #6: several top-level items in an outline file -> one root joins them.
    if (d.join_tops && d.tops.size() > 1) {
        DraftIdea root;
        root.ref   = "\x01root";
        root.title = d.title.empty() ? std::string("Imported outline") : d.title;
        d.ideas.insert(d.ideas.begin(), root);
        for (const auto& t : d.tops) d.threads.push_back({root.ref, t, 1});
        d.focus = root.ref;
    }
    return build(m, std::move(d));
}

ImportResult import_file(Map& m, const fs::path& p) {
    const auto f = format_of(p);
    if (!f) {
        m.reset();
        return {false, "Noodle can import .csv, .opml and .md files; this is " +
                           (p.extension().empty() ? std::string("a file with no extension") : p.extension().string()) + ".", {}};
    }
    std::string err;
    const auto text = read_file(p, &err);
    if (!text) { m.reset(); return {false, err, {}}; }
    return import_text(m, *f, *text, p.stem().string());
}

// ── file plumbing ───────────────────────────────────────────────────────────

std::optional<std::string> read_file(const fs::path& p, std::string* error) {
    std::ifstream in(p, std::ios::binary);
    if (!in) {
        if (error) *error = "can't read " + p.string();
        return std::nullopt;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

bool write_file(const fs::path& p, const std::string& text, std::string* error) {
    const fs::path tmp = p.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            if (error) *error = "can't write " + p.string();
            return false;
        }
        out << text;
        out.flush();
        if (!out) {
            if (error) *error = "writing " + p.string() + " failed (disk full?)";
            std::error_code ec;
            fs::remove(tmp, ec);
            return false;
        }
    }
    std::error_code ec;
    fs::rename(tmp, p, ec);
    if (ec) {
        if (error) *error = "can't write " + p.string() + ": " + ec.message();
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

// ── the outline export's reading ────────────────────────────────────────────

std::vector<Row> outline_rows(const Map& m) {
    // A view name nothing ever stores: no filter, no pins -- the whole map.
    const outline::Tree t = outline::build(m, "export");
    std::vector<Row> rows;
    std::set<Uuid> seen;
    for (const Uuid& id : t.order()) {
        const Idea* i = m.idea(id);
        if (!i || !seen.insert(id).second) continue;
        Row r;
        r.idea  = i;
        r.depth = t.depth(id);
        const auto mi = t.member.find(id);
        r.member = mi != t.member.end() && mi->second;
        const auto pi = t.parent.find(id);
        if (!r.member && pi != t.parent.end() && !pi->second.empty())
            r.edge = m.thread_between(id, pi->second);
        rows.push_back(r);
    }
    // Belt and braces: anything the reading missed is a root at the end.
    for (const Idea* i : m.ideas())
        if (seen.insert(i->id).second) rows.push_back({i, 0, false, nullptr});
    return rows;
}

// ── Draft -> Map ────────────────────────────────────────────────────────────

ImportResult build(Map& m, Draft d) {
    Map::Loading load(m);
    m.reset();
    ImportResult res;
    auto& warn = d.warnings;

    const std::size_t n = d.ideas.size();
    if (n == 0) {
        res.error = warn.empty() ? std::string("There are no ideas in it.") : warn.front();
        return res;
    }

    // References: a ref first, then a title (the first idea with it).
    std::map<std::string, std::size_t> by_ref, by_title;
    for (std::size_t k = 0; k < n; ++k) {
        auto& di = d.ideas[k];
        if (!di.ref.empty() && !by_ref.emplace(di.ref, k).second) {
            warn.push_back("Two ideas share the id \"" + di.ref + "\"; the second got a new one.");
            di.ref.clear();
        }
        by_title.emplace(di.title, k);
    }
    const auto resolve = [&](const std::string& r) -> std::optional<std::size_t> {
        if (r.empty()) return std::nullopt;
        if (auto it = by_ref.find(r); it != by_ref.end()) return it->second;
        if (auto it = by_title.find(r); it != by_title.end()) return it->second;
        return std::nullopt;
    };
    const auto shown = [](const std::string& r) {
        return r.size() > 1 && r[0] == '\x01' ? std::string("(an unnamed row)") : "\"" + r + "\"";
    };

    // Ids: keep a file's valid uuid, mint the rest.
    std::vector<Uuid> id(n);
    std::set<Uuid> used;
    for (std::size_t k = 0; k < n; ++k)
        if (Ids::valid(d.ideas[k].ref) && used.insert(d.ideas[k].ref).second) id[k] = d.ideas[k].ref;
    for (std::size_t k = 0; k < n; ++k)
        while (id[k].empty()) {
            Uuid u = m.ids().next();
            if (used.insert(u).second) id[k] = u;
        }

    // Containers.
    std::vector<std::optional<std::size_t>> holder(n);
    for (std::size_t k = 0; k < n; ++k) {
        const auto& c = d.ideas[k].container;
        if (c.empty()) continue;
        const auto h = resolve(c);
        if (!h) { warn.push_back("\"" + d.ideas[k].title + "\" is in " + shown(c) + ", which isn't in the file; left at the top level."); continue; }
        if (*h == k) { warn.push_back("\"" + d.ideas[k].title + "\" can't contain itself."); continue; }
        const auto& hk = d.ideas[*h].kind;
        if (hk && *hk != Kind::Container) {
            warn.push_back("\"" + d.ideas[k].title + "\" is in \"" + d.ideas[*h].title + "\", which is a " +
                           std::string(kind_name(*hk)) + ", not a container; left at the top level.");
            continue;
        }
        holder[k] = h;
    }
    for (std::size_t k = 0; k < n; ++k) {   // no idea inside itself, at any depth
        std::set<std::size_t> path{k};
        for (auto h = holder[k]; h; h = holder[*h])
            if (!path.insert(*h).second) {
                warn.push_back("\"" + d.ideas[k].title + "\" would end up inside itself; left at the top level.");
                holder[k].reset();
                break;
            }
    }
    std::vector<bool> holds(n, false);
    for (std::size_t k = 0; k < n; ++k)
        if (holder[k]) holds[*holder[k]] = true;

    // Threads: one per pair, none to itself, weight in range.
    struct T { std::size_t a, b; double w; };
    std::vector<T> threads;
    std::set<std::pair<std::size_t, std::size_t>> pairs;
    for (const auto& t : d.threads) {
        const auto a = resolve(t.a), b = resolve(t.b);
        if (!a || !b) {
            warn.push_back("A thread to " + shown(!a ? t.a : t.b) + " was dropped: no idea has that name.");
            continue;
        }
        if (*a == *b) continue;   // a thread to itself: nothing to join
        if (!pairs.insert({std::min(*a, *b), std::max(*a, *b)}).second) continue;   // the first wins
        double w = t.weight;
        if (!std::isfinite(w) || w <= 0) w = 1;
        threads.push_back({*a, *b, std::clamp(w, kMinWeight, kMaxWeight)});
    }

    // The focus.
    std::size_t focus = 0;
    if (const auto f = resolve(d.focus)) focus = *f;
    else {
        for (std::size_t k = 0; k < n; ++k)
            if (d.ideas[k].kind == Kind::Core) { focus = k; break; }
    }

    // Kinds the file did not give (R1.6): hops from the focus.
    std::vector<std::vector<std::size_t>> adj(n);
    for (const auto& t : threads) { adj[t.a].push_back(t.b); adj[t.b].push_back(t.a); }
    std::vector<int> hop(n, -1);
    hop[focus] = 0;
    std::deque<std::size_t> q{focus};
    while (!q.empty()) {
        const auto at = q.front();
        q.pop_front();
        for (auto nb : adj[at])
            if (hop[nb] < 0) { hop[nb] = hop[at] + 1; q.push_back(nb); }
    }

    std::int64_t order = 1;
    for (std::size_t k = 0; k < n; ++k) {
        const auto& di = d.ideas[k];
        Idea i;
        i.id    = id[k];
        i.title = di.title;
        i.notes = di.notes;
        if (di.kind) {
            i.kind = *di.kind;
            i.kind_auto = di.kind_auto;
        } else {
            i.kind_auto = true;
            i.kind = holds[k] ? Kind::Container
                   : hop[k] == 0 ? Kind::Core
                   : hop[k] == 1 ? Kind::Part
                   : hop[k] >= 2 ? Kind::Embellishment
                                 : Kind::Part;
        }
        if (holds[k] && i.kind != Kind::Container) i.kind = Kind::Container;
        i.shape = di.shape ? fit_shape(i.kind, *di.shape) : default_shape(i.kind);
        i.colour = di.colour;
        if (holder[k]) i.container = id[*holder[k]];
        i.order = order++;
        m.put(key::idea(i.id), Record{i});
    }
    for (const auto& t : threads) {
        Thread th;
        th.id = m.ids().next();
        while (used.contains(th.id)) th.id = m.ids().next();
        used.insert(th.id);
        th.a = id[t.a];
        th.b = id[t.b];
        th.weight = t.w;
        th.order = order++;
        m.put(key::thread(th.id), Record{th});
    }
    if (!d.title.empty()) m.put(key::title(), Record{MapTitle{d.title}});
    m.set_focus(id[focus]);

    if (const std::string why = m.validate(); !why.empty()) {
        m.reset();
        res.error = "The file made a map Noodle can't use: " + why;
        return res;
    }
    res.ok = true;
    res.warnings = std::move(warn);
    return res;
}

}  // namespace noodle::model::io
