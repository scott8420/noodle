// noodlefmt.cpp -- map.json both ways, the map's rules, the bundle on disk.
// (One file, both directions: CANON "a pump is one file".) The outline is
// outline.cpp. nlohmann/json stays in here.
#include "noodlefmt/noodlefmt.hpp"

#include "json.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace noodlefmt {

using nlohmann::json;

// ── values ──────────────────────────────────────────────────────────────────

std::string_view name(Kind k) {
    switch (k) {
        case Kind::Core:          return "core";
        case Kind::Part:          return "part";
        case Kind::Embellishment: return "embellishment";
        case Kind::Container:     return "container";
    }
    return "part";
}
std::string_view name(Shape s) {
    switch (s) {
        case Shape::Rect:    return "rect";
        case Shape::Rounded: return "rounded";
        case Shape::Cloud:   return "cloud";
        case Shape::Globe:   return "globe";
        case Shape::Box:     return "box";
        case Shape::Sphere:  return "sphere";
    }
    return "rounded";
}
std::optional<Kind> kind_from(std::string_view s) {
    for (Kind k : {Kind::Core, Kind::Part, Kind::Embellishment, Kind::Container})
        if (name(k) == s) return k;
    return std::nullopt;
}
std::optional<Shape> shape_from(std::string_view s) {
    for (Shape x : {Shape::Rect, Shape::Rounded, Shape::Cloud, Shape::Globe, Shape::Box, Shape::Sphere})
        if (name(x) == s) return x;
    return std::nullopt;
}
Shape default_shape(Kind k) {
    switch (k) {
        case Kind::Core:          return Shape::Globe;
        case Kind::Part:          return Shape::Rounded;
        case Kind::Embellishment: return Shape::Rect;
        case Kind::Container:     return Shape::Sphere;
    }
    return Shape::Rounded;
}
bool shape_fits(Kind k, Shape s) {
    if (k == Kind::Container) return s == Shape::Box || s == Shape::Cloud || s == Shape::Sphere;
    return s == Shape::Rect || s == Shape::Rounded || s == Shape::Cloud || s == Shape::Globe;
}

std::string to_hex(const Colour& c) {
    char buf[10];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x%02x", c.r, c.g, c.b, c.a);
    return buf;
}
std::optional<Colour> colour_from(std::string_view s) {
    if ((s.size() != 7 && s.size() != 9) || s[0] != '#') return std::nullopt;
    auto nib = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    std::uint8_t v[4] = {0, 0, 0, 255};
    for (std::size_t i = 0; i * 2 + 1 < s.size(); ++i) {
        const int hi = nib(s[1 + i * 2]), lo = nib(s[2 + i * 2]);
        if (hi < 0 || lo < 0) return std::nullopt;
        v[i] = static_cast<std::uint8_t>(hi * 16 + lo);
    }
    return Colour{v[0], v[1], v[2], v[3]};
}

bool valid_id(std::string_view s) {
    if (s.size() != 36) return false;
    for (std::size_t i = 0; i < 36; ++i) {
        const char c = s[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) { if (c != '-') return false; continue; }
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return s[14] == '4' && (s[19] == '8' || s[19] == '9' || s[19] == 'a' || s[19] == 'b');
}

const Idea* Map::idea(std::string_view id) const {
    if (id.empty()) return nullptr;
    for (const Idea& i : ideas) if (i.id == id) return &i;
    return nullptr;
}

namespace {

json vec(const Vec3& p) { return json::array({p.x, p.y, p.z}); }
bool vec_from(const json& j, Vec3& out) {
    if (!j.is_array() || j.size() != 3) return false;
    for (const auto& n : j) if (!n.is_number()) return false;
    out = {j[0].get<double>(), j[1].get<double>(), j[2].get<double>()};
    return true;
}

struct Bad { std::string why; };
[[noreturn]] void bad(const std::string& why) { throw Bad{why}; }

// A pointer, not a reference: GCC 13 flags a reference returned from a call
// with temporary arguments as possibly dangling, here falsely.
const json* need(const json& o, const char* k, json::value_t t, const std::string& where) {
    const auto it = o.find(k);
    if (it == o.end()) bad(where + ": missing \"" + k + "\"");
    if (it->type() != t && !(t == json::value_t::number_float && it->is_number()))
        bad(where + ": \"" + k + "\" has the wrong type");
    return &*it;
}
std::string str_or(const json& o, const char* k, const std::string& dflt, const std::string& where) {
    const auto it = o.find(k);
    if (it == o.end()) return dflt;
    if (!it->is_string()) bad(where + ": \"" + k + "\" is not a string");
    return it->get<std::string>();
}
std::string id_of(const json& o, const char* k, const std::string& where, bool optional = false) {
    const std::string s = optional ? str_or(o, k, "", where)
                                   : need(o, k, json::value_t::string, where)->get<std::string>();
    if (s.empty() && optional) return s;
    if (!valid_id(s)) bad(where + ": \"" + k + "\" is not a uuid: " + s);
    return s;
}

}  // namespace

// ── encode ──────────────────────────────────────────────────────────────────

std::string write(const Map& m) {
    json root = json::object();
    root["format"]  = kFormat;
    root["version"] = kVersion;
    root["meta"]    = {{"title", m.meta.title}, {"created", m.meta.created}, {"modified", m.meta.modified}};
    root["focus"]   = m.focus;

    json ideas = json::array();
    for (const Idea& i : m.ideas) {
        json o = json::object();
        o["id"]        = i.id;
        o["kind"]      = std::string(name(i.kind));
        o["kind_auto"] = i.kind_auto;
        o["shape"]     = std::string(name(i.shape));
        o["title"]     = i.title;
        o["notes"]     = i.notes;
        if (i.colour) o["colour"] = to_hex(*i.colour);
        if (!i.image.empty()) o["image"] = i.image;
        if (!i.container.empty()) o["container"] = i.container;
        ideas.push_back(std::move(o));
    }
    root["ideas"] = std::move(ideas);

    json threads = json::array();
    for (const Thread& t : m.threads)
        threads.push_back({{"id", t.id}, {"a", t.a}, {"b", t.b}, {"weight", t.weight}});
    root["threads"] = std::move(threads);

    json views = json::object();
    for (const auto& [v, st] : m.views) {
        json o = json::object();
        if (!st.pins.empty()) {
            json pins = json::object();
            for (const auto& [id, at] : st.pins) pins[id] = vec(at);
            o["pins"] = std::move(pins);
        }
        if (st.camera) {
            const Camera& c = *st.camera;
            o["camera"] = {{"target", vec(c.target)}, {"yaw", c.yaw}, {"pitch", c.pitch}, {"distance", c.distance}};
        }
        if (st.hidden) {
            json hidden = json::array();
            for (Kind k : *st.hidden) hidden.push_back(std::string(name(k)));
            o["hidden"] = std::move(hidden);
        }
        if (!o.empty()) views[v] = std::move(o);
    }
    root["views"] = std::move(views);

    // ensure_ascii off: user text is written as the UTF-8 it is.
    return root.dump(2, ' ', false, json::error_handler_t::strict) + "\n";
}

// ── decode ──────────────────────────────────────────────────────────────────

Result parse(std::string_view text, Map& out) {
    out = Map{};
    Map m;
    try {
        const json root = json::parse(text);
        if (!root.is_object()) bad("map.json is not an object");
        if (str_or(root, "format", "", "map") != kFormat) bad("not a Noodle map");
        const auto vit = root.find("version");
        if (vit == root.end()) bad("map: missing \"version\"");
        const json& ver = *vit;
        if (!ver.is_number_integer() || ver.get<long long>() < 1) bad("bad version");
        if (ver.get<long long>() > kVersion)
            bad("made by a newer Noodle (format " + std::to_string(ver.get<long long>()) + ")");
        m.version = int(ver.get<long long>());

        if (auto it = root.find("meta"); it != root.end()) {
            if (!it->is_object()) bad("meta is not an object");
            m.meta.title    = str_or(*it, "title", "", "meta");
            m.meta.created  = str_or(*it, "created", "", "meta");
            m.meta.modified = str_or(*it, "modified", "", "meta");
        }

        // Positions count on through the threads (idea 1 .. n, thread n+1 ..):
        // the messages Noodle has always given.
        std::int64_t order = 1;
        std::set<std::string> seen;
        const json& idea_list = *need(root, "ideas", json::value_t::array, "map");
        for (const auto& o : idea_list) {
            const std::string where = "idea " + std::to_string(order);
            if (!o.is_object()) bad(where + " is not an object");
            Idea i;
            i.id = id_of(o, "id", where);
            if (!seen.insert(i.id).second) bad(where + ": duplicate id " + i.id);
            const auto k = kind_from(str_or(o, "kind", "part", where));
            if (!k) bad(where + ": unknown kind");
            i.kind = *k;
            if (auto it = o.find("kind_auto"); it != o.end()) {
                if (!it->is_boolean()) bad(where + ": kind_auto is not a boolean");
                i.kind_auto = it->get<bool>();
            }
            const auto s = shape_from(str_or(o, "shape", std::string(name(default_shape(i.kind))), where));
            if (!s) bad(where + ": unknown shape");
            i.shape = *s;
            i.title = str_or(o, "title", "", where);
            i.notes = str_or(o, "notes", "", where);
            if (o.contains("colour")) {
                const auto c = colour_from(str_or(o, "colour", "", where));
                if (!c) bad(where + ": colour is not #rrggbb[aa]");
                i.colour = c;
            }
            if (o.contains("image")) {
                const std::string p = str_or(o, "image", "", where);
                if (p.empty() || p.front() == '/' || p.find("..") != std::string::npos)
                    bad(where + ": image must be a path inside the bundle");
                i.image = p;
            }
            i.container = id_of(o, "container", where, true);
            ++order;
            m.ideas.push_back(std::move(i));
        }

        std::set<std::string> tseen;
        const json& thread_list = *need(root, "threads", json::value_t::array, "map");
        for (const auto& o : thread_list) {
            const std::string where = "thread " + std::to_string(order);
            if (!o.is_object()) bad(where + " is not an object");
            Thread t;
            t.id = id_of(o, "id", where);
            if (!tseen.insert(t.id).second) bad(where + ": duplicate id " + t.id);
            t.a = id_of(o, "a", where);
            t.b = id_of(o, "b", where);
            if (auto it = o.find("weight"); it != o.end()) {
                if (!it->is_number()) bad(where + ": weight is not a number");
                t.weight = it->get<double>();
            }
            ++order;
            m.threads.push_back(std::move(t));
        }

        if (auto it = root.find("views"); it != root.end()) {
            if (!it->is_object()) bad("views is not an object");
            for (const auto& [v, o] : it->items()) {
                const std::string where = "view " + v;
                if (!o.is_object()) bad(where + " is not an object");
                View st;
                if (auto p = o.find("pins"); p != o.end()) {
                    if (!p->is_object()) bad(where + ": pins is not an object");
                    for (const auto& [id, at] : p->items()) {
                        Vec3 pos;
                        if (!valid_id(id) || !vec_from(at, pos)) bad(where + ": bad pin " + id);
                        st.pins[id] = pos;
                    }
                }
                if (auto c = o.find("camera"); c != o.end()) {
                    if (!c->is_object()) bad(where + ": camera is not an object");
                    Camera cam;
                    if (auto t = c->find("target"); t != c->end() && !vec_from(*t, cam.target))
                        bad(where + ": camera target");
                    const auto num = [&](const char* k, double d) {
                        auto f = c->find(k);
                        if (f == c->end()) return d;
                        if (!f->is_number()) bad(where + ": camera " + k + " is not a number");
                        return f->get<double>();
                    };
                    cam.yaw      = num("yaw", 0.0);
                    cam.pitch    = num("pitch", 0.0);
                    cam.distance = num("distance", 10.0);
                    st.camera = cam;
                }
                if (auto h = o.find("hidden"); h != o.end()) {
                    if (!h->is_array()) bad(where + ": hidden is not an array");
                    std::vector<Kind> ks;
                    for (const auto& n : *h) {
                        const auto k = n.is_string() ? kind_from(n.get<std::string>()) : std::nullopt;
                        if (!k) bad(where + ": unknown kind in hidden");
                        ks.push_back(*k);
                    }
                    st.hidden = std::move(ks);
                }
                m.views[v] = std::move(st);
            }
        }

        m.focus = id_of(root, "focus", "map", true);
    } catch (const Bad& b) {
        return {false, b.why};
    } catch (const json::exception& e) {
        return {false, std::string("not valid JSON: ") + e.what()};
    }
    out = std::move(m);
    return {true, {}};
}

// ── the map's rules ─────────────────────────────────────────────────────────

Result check(const Map& m) {
    std::map<std::string, const Idea*> by_id;
    for (const Idea& i : m.ideas)
        if (!by_id.emplace(i.id, &i).second) return {false, "idea " + i.id + ": duplicate id"};
    const auto find = [&](const std::string& id) -> const Idea* {
        auto it = by_id.find(id);
        return it == by_id.end() ? nullptr : it->second;
    };
    for (const Idea& i : m.ideas) {
        if (!shape_fits(i.kind, i.shape))
            return {false, "idea " + i.id + ": shape " + std::string(name(i.shape)) + " does not fit kind " +
                               std::string(name(i.kind))};
        if (i.container.empty()) continue;
        const Idea* c = find(i.container);
        if (!c) return {false, "idea " + i.id + ": container " + i.container + " is missing"};
        if (c->kind != Kind::Container) return {false, "idea " + i.id + ": container " + i.container + " is not a container"};
        std::string at = i.container;
        for (std::size_t n = 0; !at.empty(); ++n) {
            if (at == i.id || n > m.ideas.size()) return {false, "idea " + i.id + ": container cycle"};
            const Idea* up = find(at);
            at = up ? up->container : std::string{};
        }
    }
    std::set<std::pair<std::string, std::string>> pairs;
    std::set<std::string> tids;
    for (const Thread& t : m.threads) {
        if (!tids.insert(t.id).second) return {false, "thread " + t.id + ": duplicate id"};
        if (t.a == t.b) return {false, "thread " + t.id + ": joins an idea to itself"};
        if (!find(t.a) || !find(t.b)) return {false, "thread " + t.id + ": an end is missing"};
        if (!(t.weight >= kMinWeight && t.weight <= kMaxWeight)) return {false, "thread " + t.id + ": weight out of range"};
        if (!pairs.insert(std::minmax(t.a, t.b)).second) return {false, "thread " + t.id + ": second thread for one pair"};
    }
    for (const auto& [v, st] : m.views)
        for (const auto& [id, at] : st.pins)
            if (!find(id)) return {false, "pin " + v + "|" + id + ": idea is missing"};
    if (!m.focus.empty() && !find(m.focus)) return {false, "focus " + m.focus + " is missing"};
    return {true, {}};
}

// ── the bundle ──────────────────────────────────────────────────────────────

namespace fs = std::filesystem;

bool is_bundle(const fs::path& dir) {
    std::error_code ec;
    return fs::is_directory(dir, ec) && fs::is_regular_file(dir / kMapFile, ec);
}

Result read_bundle(const fs::path& path, Map& out) {
    out = Map{};
    std::error_code ec;
    const fs::path file = fs::is_directory(path, ec) ? path / kMapFile : path;
    std::ifstream in(file, std::ios::binary);
    if (!in) return {false, "can't open " + file.string()};
    std::ostringstream ss;
    ss << in.rdbuf();
    Map m;
    if (Result r = parse(ss.str(), m); !r) return r;
    if (Result r = check(m); !r) return r;
    out = std::move(m);
    return {true, {}};
}

Result write_bundle(const fs::path& dir, const Map& m) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) return {false, "can't make " + dir.string() + ": " + ec.message()};
    const fs::path file = dir / kMapFile, tmp = dir / (std::string(kMapFile) + ".tmp");
    {
        std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
        if (!o) return {false, "can't write " + tmp.string()};
        o << write(m);
        o.flush();
        if (!o) return {false, "can't write " + tmp.string()};
    }
    fs::rename(tmp, file, ec);
    if (ec) return {false, "can't replace " + file.string() + ": " + ec.message()};
    return {true, {}};
}

fs::path image_path(const fs::path& bundle, const Idea& i) {
    if (i.image.empty()) return {};
    return bundle / i.image;
}

}  // namespace noodlefmt
