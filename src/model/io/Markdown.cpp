#include "model/io/Interchange.hpp"

#include <cctype>

// model::io -- Markdown, in and out (M8, s012). One file, both directions.
//
// Out: the map read from its focus (outline_rows), as a nested list for a
// writer to read or paste (and for Folio, R8.1):
//
//   # The map's title
//
//   - The focus
//     > its notes, one quoted line per line
//     - An idea one hop out
//       - ...
//
// Notes are a quote under the item: a quote may follow an item's line with
// no blank line, so the list stays tight and the notes can't run into the
// title. Two spaces per level. Kinds, shapes, colours and ids are not
// written: Markdown is for reading (OPML and CSV keep the whole map).
//
// In: a nested list (- * + or 1. / 1), any indent), and headings. Headings
// nest by level and a list nests under the heading above it. A "> " line, or
// a plain paragraph, is the notes of the item or heading above it. A single
// "# " heading at the top that is the only one is the map's title, not an
// idea (Noodle writes one); several top-level items are then joined to a
// root of that name (#6). Fenced code goes into the notes as it is.

namespace noodle::model::io {

namespace {

std::string one_line(std::string s) {
    for (char& c : s) if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    return trim(s);
}

int indent_of(const std::string& l) {
    int n = 0;
    for (char c : l) {
        if (c == ' ') ++n;
        else if (c == '\t') n += 4;
        else break;
    }
    return n;
}

// "# Title" -> level 1..6, text; 0 if not a heading.
int heading(const std::string& t, std::string& text) {
    std::size_t h = 0;
    while (h < t.size() && t[h] == '#') ++h;
    if (h == 0 || h > 6 || (h < t.size() && t[h] != ' ' && t[h] != '\t')) return 0;
    text = trim(t.substr(h));
    while (!text.empty() && text.back() == '#') text.pop_back();   // closing #s
    text = trim(text);
    return int(h);
}

// "- item" / "1. item" -> true, text.
bool item(const std::string& t, std::string& text) {
    std::size_t k = 0;
    if (!t.empty() && (t[0] == '-' || t[0] == '*' || t[0] == '+')) k = 1;
    else {
        while (k < t.size() && std::isdigit(static_cast<unsigned char>(t[k]))) ++k;
        if (k == 0 || k > 9 || k >= t.size() || (t[k] != '.' && t[k] != ')')) return false;
        ++k;
    }
    if (k < t.size() && t[k] != ' ' && t[k] != '\t') return false;
    // "---" / "***" is a rule, not an item.
    if (t.find_first_not_of(std::string(1, t[0]) + " ") == std::string::npos && t.size() >= 3) return false;
    text = trim(t.substr(k));
    // A task box: "[ ] " / "[x] ".
    if (text.size() >= 3 && text[0] == '[' && text[2] == ']' && (text[1] == ' ' || text[1] == 'x' || text[1] == 'X'))
        text = trim(text.substr(3));
    return true;
}

// "---", "***", "___", "- - -": a rule; nothing to keep.
bool rule(const std::string& t) {
    if (t.empty() || (t[0] != '-' && t[0] != '*' && t[0] != '_')) return false;
    int n = 0;
    for (char c : t) {
        if (c == t[0]) ++n;
        else if (c != ' ') return false;
    }
    return n >= 3;
}

}  // namespace

std::string to_markdown(const Map& m) {
    std::string out = "# " + (m.title().empty() ? std::string("Untitled") : one_line(m.title())) + "\n\n";
    for (const auto& r : outline_rows(m)) {
        const std::string pad(std::size_t(2 * r.depth), ' ');
        const std::string title = one_line(r.idea->title);
        out += pad + "- " + (title.empty() ? std::string("Untitled") : title) + "\n";
        if (r.idea->notes.empty()) continue;
        std::size_t at = 0;
        const std::string& n = r.idea->notes;
        while (at <= n.size()) {
            const auto nl = n.find('\n', at);
            std::string line = n.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            out += pad + "  >" + (line.empty() ? "" : " " + line) + "\n";
            if (nl == std::string::npos) break;
            at = nl + 1;
        }
    }
    return out;
}

Draft markdown_draft(const std::string& text0) {
    Draft d;
    std::string text = text0;
    if (text.rfind("\xEF\xBB\xBF", 0) == 0) text.erase(0, 3);

    std::vector<std::string> lines;
    {
        std::size_t at = 0;
        while (at <= text.size()) {
            const auto nl = text.find('\n', at);
            std::string l = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
            if (!l.empty() && l.back() == '\r') l.pop_back();
            lines.push_back(l);
            if (nl == std::string::npos) break;
            at = nl + 1;
        }
    }

    // The title: the only "# " heading, at the top (before any item).
    int h1s = 0;
    bool h1_first = false, seen_content = false, fence = false;
    for (const auto& l : lines) {
        const std::string t = trim(l);
        if (t.rfind("```", 0) == 0 || t.rfind("~~~", 0) == 0) { fence = !fence; continue; }
        if (fence || t.empty()) continue;
        std::string h, it;
        const int lv = heading(t, h);
        if (lv == 1) {
            if (!seen_content) h1_first = true;
            ++h1s;
        }
        if (lv || item(t, it)) seen_content = true;   // plain text before it doesn't count
    }
    const bool title_mode = h1s == 1 && h1_first;

    struct Open { int rank; std::size_t idea; };
    std::vector<Open> stack;          // the open nodes, outermost first
    std::vector<int>  indents;        // the current list's indents
    std::optional<std::size_t> cur;   // the node notes go to
    bool gap = false;                 // a blank line since the last notes line
    bool skipped = false;
    fence = false;
    int counter = 0;

    const auto add = [&](int rank, const std::string& title) {
        while (!stack.empty() && stack.back().rank >= rank) stack.pop_back();
        DraftIdea di;
        di.ref = "\x01m" + std::to_string(++counter);
        di.title = title;
        if (stack.empty()) d.tops.push_back(di.ref);
        else d.threads.push_back({d.ideas[stack.back().idea].ref, di.ref, 1});
        d.ideas.push_back(std::move(di));
        stack.push_back({rank, d.ideas.size() - 1});
        cur = d.ideas.size() - 1;
        gap = false;
    };
    const auto note = [&](const std::string& line) {
        if (!cur) { if (!trim(line).empty()) skipped = true; return; }
        std::string& n = d.ideas[*cur].notes;
        if (!n.empty()) n += gap ? "\n\n" : "\n";
        n += line;
        gap = false;
    };

    for (const auto& l : lines) {
        const std::string t = trim(l);
        if (t.rfind("```", 0) == 0 || t.rfind("~~~", 0) == 0) { fence = !fence; note(t); continue; }
        if (fence) { note(l); continue; }
        if (t.empty()) { if (cur && !d.ideas[*cur].notes.empty()) gap = true; continue; }
        if (rule(t)) continue;

        std::string h;
        if (const int lv = heading(t, h)) {
            indents.clear();
            if (title_mode && lv == 1) { d.title = h; stack.clear(); cur.reset(); continue; }
            add(lv, h);
            continue;
        }
        std::string it;
        if (item(t, it)) {
            const int ind = indent_of(l);
            while (!indents.empty() && ind < indents.back()) indents.pop_back();
            if (indents.empty() || ind > indents.back()) indents.push_back(ind);
            add(100 + int(indents.size()), it);
            continue;
        }
        if (t[0] == '>') {
            std::string q = t.substr(1);
            if (!q.empty() && q[0] == ' ') q.erase(0, 1);
            if (q.empty()) { if (cur && !d.ideas[*cur].notes.empty()) gap = true; continue; }
            note(q);
            continue;
        }
        note(t);
    }
    if (skipped) d.warnings.push_back("Text before the first heading or list item was left out.");
    d.join_tops = true;
    return d;
}

}  // namespace noodle::model::io
