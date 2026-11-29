#include "model/io/Interchange.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>

// model::io -- CSV, in and out (M8, s012). One file, both directions (CANON:
// a pump is one file).
//
// Out (one row per idea, creation order; RFC 4180 quoting):
//   id,title,kind,kind_auto,shape,colour,container,notes,threads
//   threads = "<uuid>[:<weight>];..." -- each thread once, on the row of its
//   first end; ":1" is left off.
// In: a header row names the columns, in any order, any case; unknown
// columns are ignored. Accepted names: id; title / name / idea / text;
// kind; kind_auto; shape; colour / color; container / group / in;
// notes / note / description; threads / links; parent (joins the row to
// that idea). References are ids or titles. No recognised header: column 1
// is the title, column 2 the notes. Comma, semicolon or tab separated (the
// header's first line decides). A UTF-8 BOM is skipped.

namespace noodle::model::io {

namespace {

bool needs_quotes(const std::string& s) {
    if (s.empty()) return false;
    if (s.front() == ' ' || s.back() == ' ') return true;
    return s.find_first_of(",\"\r\n;\t") != std::string::npos;
}

std::string cell(const std::string& s) {
    if (!needs_quotes(s)) return s;
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + "\"";
}

// RFC 4180 rows. Quoted cells may hold the separator, "" and newlines.
std::vector<std::vector<std::string>> rows_of(const std::string& text, char sep) {
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> row;
    std::string cur;
    bool quoted = false, any = false;
    std::size_t i = 0;
    if (text.rfind("\xEF\xBB\xBF", 0) == 0) i = 3;
    for (; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) {
            if (c == '"') {
                if (i + 1 < text.size() && text[i + 1] == '"') { cur += '"'; ++i; }
                else quoted = false;
            } else cur += c;
            continue;
        }
        if (c == '"') { quoted = true; any = true; }
        else if (c == sep) { row.push_back(cur); cur.clear(); any = true; }
        else if (c == '\r') {}
        else if (c == '\n') {
            row.push_back(cur);
            rows.push_back(std::move(row));
            row.clear(); cur.clear(); any = false;
        } else { cur += c; any = true; }
    }
    if (any || !cur.empty() || !row.empty()) { row.push_back(cur); rows.push_back(std::move(row)); }
    return rows;
}

char separator_of(const std::string& text) {
    const std::string first = text.substr(0, text.find('\n'));
    auto count = [&](char c) { return std::count(first.begin(), first.end(), c); };
    const auto commas = count(','), semis = count(';'), tabs = count('\t');
    if (tabs > commas && tabs >= semis) return '\t';
    if (semis > commas) return ';';
    return ',';
}

bool truthy(const std::string& s) {
    const std::string v = lower(trim(s));
    return v == "true" || v == "yes" || v == "y" || v == "1";
}

}  // namespace

std::string to_csv(const Map& m) {
    std::string out = "id,title,kind,kind_auto,shape,colour,container,notes,threads\n";
    std::map<Uuid, std::vector<const Thread*>> on_row;
    for (const Thread* t : m.threads()) on_row[t->a].push_back(t);
    for (const Idea* i : m.ideas()) {
        std::string threads;
        for (const Thread* t : on_row[i->id]) {
            if (!threads.empty()) threads += ';';
            threads += t->b;
            if (t->weight != 1) threads += ":" + number_text(t->weight);
        }
        out += cell(i->id) + ',' + cell(i->title) + ',' + std::string(kind_name(i->kind)) + ',' +
               (i->kind_auto ? "true" : "false") + ',' + std::string(shape_name(i->shape)) + ',' +
               (i->colour ? colour_hex(*i->colour) : std::string()) + ',' + cell(i->container) + ',' +
               cell(i->notes) + ',' + cell(threads) + '\n';
    }
    return out;
}

Draft csv_draft(const std::string& text) {
    Draft d;
    const auto rows = rows_of(text, separator_of(text));
    if (rows.empty()) return d;

    // The header: which column is which.
    std::map<std::string, int> col;
    static const std::map<std::string, std::string> names = {
        {"id", "id"},         {"uuid", "id"},
        {"title", "title"},   {"name", "title"},       {"idea", "title"},   {"text", "title"},
        {"kind", "kind"},     {"kind_auto", "kind_auto"},
        {"shape", "shape"},
        {"colour", "colour"}, {"color", "colour"},
        {"container", "container"}, {"group", "container"}, {"in", "container"},
        {"notes", "notes"},   {"note", "notes"},       {"description", "notes"},
        {"threads", "threads"}, {"links", "threads"},
        {"parent", "parent"},
    };
    for (int c = 0; c < int(rows[0].size()); ++c)
        if (auto it = names.find(lower(trim(rows[0][c]))); it != names.end()) col.emplace(it->second, c);
    const bool header = col.contains("title");
    if (!header) { col = {{"title", 0}, {"notes", 1}}; }

    const auto get = [&](const std::vector<std::string>& r, const char* name) -> std::string {
        const auto it = col.find(name);
        return it == col.end() || it->second >= int(r.size()) ? std::string() : r[it->second];
    };

    std::size_t line = 0;
    for (std::size_t k = header ? 1 : 0; k < rows.size(); ++k) {
        const auto& r = rows[k];
        line = k + 1;
        bool blank = true;
        for (const auto& c : r) if (!trim(c).empty()) { blank = false; break; }
        if (blank) continue;

        DraftIdea di;
        di.ref = trim(get(r, "id"));
        if (di.ref.empty()) di.ref = "\x01row" + std::to_string(line);
        di.title = trim(get(r, "title"));
        di.notes = get(r, "notes");
        if (const std::string kt = lower(trim(get(r, "kind"))); !kt.empty()) {
            if (const auto kk = kind_from(kt)) {
                di.kind = kk;
                const std::string ka = get(r, "kind_auto");
                di.kind_auto = !trim(ka).empty() && truthy(ka);
            } else
                d.warnings.push_back("Row " + std::to_string(line) + ": unknown kind \"" + kt + "\"; guessed instead.");
        }
        if (const std::string st = lower(trim(get(r, "shape"))); !st.empty()) {
            if (const auto s = shape_from(st)) di.shape = s;
            else d.warnings.push_back("Row " + std::to_string(line) + ": unknown shape \"" + st + "\".");
        }
        if (const std::string ct = trim(get(r, "colour")); !ct.empty()) {
            if (const auto c = colour_from_hex(ct)) di.colour = c;
            else d.warnings.push_back("Row " + std::to_string(line) + ": colour \"" + ct + "\" is not #rrggbb.");
        }
        di.container = trim(get(r, "container"));

        // threads: "ref[:weight];..." -- a ref may itself hold ':' (a title),
        // so only a number after the LAST ':' is a weight.
        const std::string ts = get(r, "threads");
        std::size_t at = 0;
        while (at <= ts.size()) {
            const auto semi = ts.find(';', at);
            std::string part = trim(ts.substr(at, semi == std::string::npos ? std::string::npos : semi - at));
            at = semi == std::string::npos ? ts.size() + 1 : semi + 1;
            if (part.empty()) continue;
            double w = 1;
            if (const auto colon = part.rfind(':'); colon != std::string::npos) {
                const std::string tail = trim(part.substr(colon + 1));
                char* end = nullptr;
                const double v = std::strtod(tail.c_str(), &end);
                if (!tail.empty() && end && *end == '\0') { w = v; part = trim(part.substr(0, colon)); }
            }
            d.threads.push_back({di.ref, part, w});
        }
        if (const std::string p = trim(get(r, "parent")); !p.empty()) d.threads.push_back({di.ref, p, 1});
        d.ideas.push_back(std::move(di));
    }
    return d;
}

}  // namespace noodle::model::io
