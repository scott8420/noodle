#include "model/io/Interchange.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>

// model::io -- OPML 2.0, in and out (M8, s012). One file, both directions.
//
// Out: the map read from its focus (outline_rows: the Outline view's reading,
// no filter). Each idea is an <outline text=".." _note="..">; the standard
// attributes are all another outliner needs. Noodle's own attributes ride in
// the noodle: namespace so a Noodle -> OPML -> Noodle trip keeps the map:
//   noodle:id      the idea's uuid
//   noodle:kind    + noodle:kind-auto="true" when Noodle guessed it
//   noodle:shape, noodle:colour
//   noodle:container  the uuid of the container it is in
//   noodle:member  "true": INSIDE its parent (a container), not threaded to it
//   noodle:weight  the thread to its parent, when not 1
//   noodle:links   the threads the outline does not show: "<uuid>[:w];..."
//                  (each once, on the row that comes first)
// In: any OPML. <head><title> is the map's title; each <outline> an idea
// (text, else title), _note its notes; a child is threaded to its parent.
// A file Noodle wrote (it declares the noodle: namespace) comes back as it
// was; from anywhere else, several top-level outlines are joined to a root
// named after the title (#6).
//
// The XML reader is a small one, enough for OPML: elements, attributes,
// the five entities and numeric references, comments, <?..?>, <!DOCTYPE>,
// CDATA. No namespaces beyond the literal "noodle:" prefix.

namespace noodle::model::io {

namespace {

constexpr const char* kNs = "https://github.com/scott8420/noodle/opml";

// ── writing ─────────────────────────────────────────────────────────────────

std::string attr(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        switch (c) {
            case '&':  out += "&amp;"; break;
            case '<':  out += "&lt;"; break;
            case '>':  out += "&gt;"; break;
            case '"':  out += "&quot;"; break;
            case '\n': out += "&#10;"; break;
            case '\r': break;
            case '\t': out += "&#9;"; break;
            default:
                if (c < 0x20) break;   // not allowed in XML 1.0
                out += char(c);
        }
    }
    return out;
}

// ── reading ─────────────────────────────────────────────────────────────────

struct Node {
    std::string name;
    std::map<std::string, std::string> attrs;
    std::string text;
    std::vector<std::unique_ptr<Node>> kids;
    const Node* child(const std::string& n) const {
        for (const auto& k : kids) if (k->name == n) return k.get();
        return nullptr;
    }
};

struct Bad { std::string why; };

void put_utf8(std::string& out, unsigned long cp) {
    if (cp < 0x80) out += char(cp);
    else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x110000) {
        out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 0x3F));
        out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F));
    }
}

std::string unescape(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') { out += s[i]; continue; }
        const auto semi = s.find(';', i);
        if (semi == std::string::npos || semi - i > 10) { out += s[i]; continue; }
        const std::string e = s.substr(i + 1, semi - i - 1);
        if (e == "amp") out += '&';
        else if (e == "lt") out += '<';
        else if (e == "gt") out += '>';
        else if (e == "quot") out += '"';
        else if (e == "apos") out += '\'';
        else if (!e.empty() && e[0] == '#') {
            const bool hex = e.size() > 1 && (e[1] == 'x' || e[1] == 'X');
            const unsigned long cp = std::strtoul(e.c_str() + (hex ? 2 : 1), nullptr, hex ? 16 : 10);
            put_utf8(out, cp);
        } else { out += s.substr(i, semi - i + 1); }
        i = semi;
    }
    return out;
}

class Reader {
public:
    explicit Reader(const std::string& s) : m_s(s) {}

    std::unique_ptr<Node> document() {
        if (m_s.rfind("\xEF\xBB\xBF", 0) == 0) m_i = 3;
        skip_misc();
        if (m_i >= m_s.size() || m_s[m_i] != '<') throw Bad{"not an XML file"};
        auto root = element();
        return root;
    }

private:
    bool at(const char* lit) const { return m_s.compare(m_i, std::char_traits<char>::length(lit), lit) == 0; }
    void skip_ws() { while (m_i < m_s.size() && std::isspace(static_cast<unsigned char>(m_s[m_i]))) ++m_i; }
    void skip_to(const char* end) {
        const auto e = m_s.find(end, m_i);
        if (e == std::string::npos) throw Bad{"the file ends inside a tag"};
        m_i = e + std::char_traits<char>::length(end);
    }
    // Whitespace, <?..?>, <!-- -->, <!DOCTYPE ..>.
    void skip_misc() {
        for (;;) {
            skip_ws();
            if (at("<?")) skip_to("?>");
            else if (at("<!--")) skip_to("-->");
            else if (at("<!DOCTYPE") || at("<!doctype")) skip_to(">");
            else return;
        }
    }
    std::string name() {
        const std::size_t b = m_i;
        while (m_i < m_s.size()) {
            const char c = m_s[m_i];
            if (std::isspace(static_cast<unsigned char>(c)) || c == '>' || c == '/' || c == '=') break;
            ++m_i;
        }
        if (m_i == b) throw Bad{"a tag with no name"};
        return m_s.substr(b, m_i - b);
    }
    std::unique_ptr<Node> element() {
        ++m_i;   // '<'
        auto n = std::make_unique<Node>();
        n->name = name();
        for (;;) {
            skip_ws();
            if (m_i >= m_s.size()) throw Bad{"the file ends inside <" + n->name + ">"};
            if (at("/>")) { m_i += 2; return n; }
            if (m_s[m_i] == '>') { ++m_i; break; }
            const std::string a = name();
            skip_ws();
            if (m_i >= m_s.size() || m_s[m_i] != '=') throw Bad{"attribute " + a + " has no value"};
            ++m_i;
            skip_ws();
            if (m_i >= m_s.size() || (m_s[m_i] != '"' && m_s[m_i] != '\'')) throw Bad{"attribute " + a + " is not quoted"};
            const char q = m_s[m_i++];
            const auto e = m_s.find(q, m_i);
            if (e == std::string::npos) throw Bad{"attribute " + a + " is not closed"};
            n->attrs[a] = unescape(m_s.substr(m_i, e - m_i));
            m_i = e + 1;
        }
        // Content.
        for (;;) {
            if (m_i >= m_s.size()) throw Bad{"<" + n->name + "> is never closed"};
            if (at("</")) {
                m_i += 2;
                const std::string close = name();
                if (close != n->name) throw Bad{"<" + n->name + "> is closed by </" + close + ">"};
                skip_ws();
                if (m_i >= m_s.size() || m_s[m_i] != '>') throw Bad{"a broken closing tag"};
                ++m_i;
                return n;
            }
            if (at("<!--")) { skip_to("-->"); continue; }
            if (at("<![CDATA[")) {
                m_i += 9;
                const auto e = m_s.find("]]>", m_i);
                if (e == std::string::npos) throw Bad{"CDATA is never closed"};
                n->text += m_s.substr(m_i, e - m_i);
                m_i = e + 3;
                continue;
            }
            if (at("<?")) { skip_to("?>"); continue; }
            if (m_s[m_i] == '<') { n->kids.push_back(element()); continue; }
            const auto e = m_s.find('<', m_i);
            const auto end = e == std::string::npos ? m_s.size() : e;
            n->text += unescape(m_s.substr(m_i, end - m_i));
            m_i = end;
        }
    }

    const std::string& m_s;
    std::size_t m_i = 0;
};

std::string get(const Node& n, const char* a) {
    const auto it = n.attrs.find(a);
    return it == n.attrs.end() ? std::string() : it->second;
}

void walk(const Node& o, const std::string& parent, bool noodle, Draft& d, int& counter) {
    DraftIdea di;
    di.ref = trim(get(o, "noodle:id"));
    if (di.ref.empty()) di.ref = "\x01o" + std::to_string(++counter);
    std::string text = o.attrs.contains("text") ? get(o, "text") : get(o, "title");
    for (char& c : text) if (c == '\n' || c == '\r') c = ' ';
    di.title = trim(text);
    di.notes = get(o, "_note");
    if (const std::string k = lower(trim(get(o, "noodle:kind"))); !k.empty()) {
        if (const auto kk = kind_from(k)) {
            di.kind = kk;
            di.kind_auto = lower(get(o, "noodle:kind-auto")) == "true";
        } else d.warnings.push_back("\"" + di.title + "\": unknown kind \"" + k + "\"; guessed instead.");
    }
    if (const auto s = shape_from(lower(trim(get(o, "noodle:shape"))))) di.shape = s;
    if (const std::string c = get(o, "noodle:colour"); !c.empty()) di.colour = colour_from_hex(c);

    // A Noodle file names the container outright: an idea inside one may hang
    // under a sibling in the outline (a container's own level reads round its
    // own focus), so the outline parent alone can't say.
    if (noodle) di.container = trim(get(o, "noodle:container"));
    if (parent.empty()) d.tops.push_back(di.ref);
    else if (noodle && lower(get(o, "noodle:member")) == "true") {}   // inside it: no thread
    else {
        double w = 1;
        if (const std::string ws = trim(get(o, "noodle:weight")); !ws.empty()) w = std::strtod(ws.c_str(), nullptr);
        d.threads.push_back({parent, di.ref, w});
    }
    // noodle:links -- the threads the tree doesn't show.
    const std::string links = get(o, "noodle:links");
    std::size_t at = 0;
    while (at < links.size()) {
        const auto semi = links.find(';', at);
        std::string part = trim(links.substr(at, semi == std::string::npos ? std::string::npos : semi - at));
        at = semi == std::string::npos ? links.size() : semi + 1;
        if (part.empty()) continue;
        double w = 1;
        if (const auto colon = part.rfind(':'); colon != std::string::npos) {
            w = std::strtod(part.c_str() + colon + 1, nullptr);
            part = part.substr(0, colon);
        }
        d.threads.push_back({di.ref, part, w});
    }
    const std::string me = di.ref;
    d.ideas.push_back(std::move(di));
    for (const auto& k : o.kids)
        if (k->name == "outline") walk(*k, me, noodle, d, counter);
}

}  // namespace

std::string to_opml(const Map& m) {
    const auto rows = outline_rows(m);
    std::map<Uuid, std::size_t> row_of;
    for (std::size_t k = 0; k < rows.size(); ++k) row_of[rows[k].idea->id] = k;
    // Threads the tree shows (an edge to a parent); the rest are links, each
    // written once, on the row that comes first.
    std::set<Uuid> shown;
    for (const auto& r : rows) if (r.edge) shown.insert(r.edge->id);
    std::map<Uuid, std::vector<const Thread*>> links;
    for (const Thread* t : m.threads()) {
        if (shown.contains(t->id)) continue;
        const Uuid& first = row_of[t->a] <= row_of[t->b] ? t->a : t->b;
        links[first].push_back(t);
    }

    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out += "<opml version=\"2.0\" xmlns:noodle=\"" + std::string(kNs) + "\">\n";
    out += "  <head>\n";
    out += "    <title>" + attr(m.title()) + "</title>\n";
    if (!m.meta().created.empty()) out += "    <dateCreated>" + attr(m.meta().created) + "</dateCreated>\n";
    out += "  </head>\n  <body>\n";
    int open = 0;   // depth of the last row written (its tag still open)
    for (std::size_t k = 0; k < rows.size(); ++k) {
        const auto& r = rows[k];
        const Idea& i = *r.idea;
        const std::string pad(std::size_t(4 + 2 * r.depth), ' ');
        std::string a = "text=\"" + attr(i.title) + "\"";
        if (!i.notes.empty()) a += " _note=\"" + attr(i.notes) + "\"";
        a += " noodle:id=\"" + i.id + "\" noodle:kind=\"" + std::string(kind_name(i.kind)) + "\"";
        if (i.kind_auto) a += " noodle:kind-auto=\"true\"";
        a += " noodle:shape=\"" + std::string(shape_name(i.shape)) + "\"";
        if (i.colour) a += " noodle:colour=\"" + colour_hex(*i.colour) + "\"";
        if (!i.container.empty()) a += " noodle:container=\"" + i.container + "\"";
        if (r.member) a += " noodle:member=\"true\"";
        if (r.edge && r.edge->weight != 1) a += " noodle:weight=\"" + number_text(r.edge->weight) + "\"";
        if (auto it = links.find(i.id); it != links.end()) {
            std::string l;
            for (const Thread* t : it->second) {
                if (!l.empty()) l += ';';
                l += t->a == i.id ? t->b : t->a;
                if (t->weight != 1) l += ":" + number_text(t->weight);
            }
            a += " noodle:links=\"" + l + "\"";
        }
        const bool has_kids = k + 1 < rows.size() && rows[k + 1].depth > r.depth;
        out += pad + "<outline " + a + (has_kids ? ">\n" : "/>\n");
        open = r.depth;
        // Close what ends here: every open level deeper than the next row's.
        const int next = k + 1 < rows.size() ? rows[k + 1].depth : 0;
        if (!has_kids)
            for (int dd = open - 1; dd >= next; --dd) out += std::string(std::size_t(4 + 2 * dd), ' ') + "</outline>\n";
    }
    out += "  </body>\n</opml>\n";
    return out;
}

Draft opml_draft(const std::string& text) {
    Draft d;
    std::unique_ptr<Node> root;
    try {
        root = Reader(text).document();
    } catch (const Bad& b) {
        d.warnings.push_back("Not readable as OPML: " + b.why + ".");
        return d;
    }
    if (root->name != "opml") {
        d.warnings.push_back("Not an OPML file (it starts with <" + root->name + ">).");
        return d;
    }
    const bool noodle = root->attrs.contains("xmlns:noodle");
    if (const Node* head = root->child("head"))
        if (const Node* t = head->child("title")) d.title = trim(t->text);
    const Node* body = root->child("body");
    if (!body) { d.warnings.push_back("The OPML file has no <body>."); return d; }
    int counter = 0;
    for (const auto& k : body->kids)
        if (k->name == "outline") walk(*k, "", noodle, d, counter);
    d.join_tops = !noodle;
    return d;
}

}  // namespace noodle::model::io
