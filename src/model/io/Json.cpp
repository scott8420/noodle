#include "model/io/Json.hpp"

#include "json.hpp"

#include <cstdio>

namespace noodle::model::io {

using nlohmann::json;

namespace {

std::string colour_hex(const Colour& c) {
    char buf[10];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x%02x", c.r, c.g, c.b, c.a);
    return buf;
}
std::optional<Colour> colour_from(const std::string& s) {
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
json vec(const Vec3& p) { return json::array({p.x, p.y, p.z}); }
bool vec_from(const json& j, Vec3& out) {
    if (!j.is_array() || j.size() != 3) return false;
    for (const auto& n : j) if (!n.is_number()) return false;
    out = {j[0].get<double>(), j[1].get<double>(), j[2].get<double>()};
    return true;
}

struct Bad { std::string why; };
[[noreturn]] void bad(const std::string& why) { throw Bad{why}; }

// Returns a pointer (not a reference): GCC 13 flags a reference returned from a
// call with temporary arguments as possibly dangling, here falsely.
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
Uuid id_of(const json& o, const char* k, const std::string& where, bool optional = false) {
    const std::string s = optional ? str_or(o, k, "", where)
                                   : need(o, k, json::value_t::string, where)->get<std::string>();
    if (s.empty() && optional) return s;
    if (!Ids::valid(s)) bad(where + ": \"" + k + "\" is not a uuid: " + s);
    return s;
}

}  // namespace

// ── encode ──────────────────────────────────────────────────────────────────

std::string to_json(const Map& m) {
    json root = json::object();
    root["format"]  = "noodle";
    root["version"] = kFormatVersion;
    root["meta"]    = {{"title", m.title()}, {"created", m.meta().created}, {"modified", m.meta().modified}};
    root["focus"]   = m.focus();

    json ideas = json::array();
    for (auto* i : m.ideas()) {
        json o = json::object();
        o["id"]        = i->id;
        o["kind"]      = std::string(kind_name(i->kind));
        o["kind_auto"] = i->kind_auto;
        o["shape"]     = std::string(shape_name(i->shape));
        o["title"]     = i->title;
        o["notes"]     = i->notes;
        if (i->colour) o["colour"] = colour_hex(*i->colour);
        if (i->image)  o["image"]  = i->image->path;
        if (!i->container.empty()) o["container"] = i->container;
        ideas.push_back(std::move(o));
    }
    root["ideas"] = std::move(ideas);

    json threads = json::array();
    for (auto* t : m.threads())
        threads.push_back({{"id", t->id}, {"a", t->a}, {"b", t->b}, {"weight", t->weight}});
    root["threads"] = std::move(threads);

    // Every view that has pins or a non-default state; sorted by name (std::map).
    std::map<ViewId, json> vs;
    for (const auto& v : m.pinned_views()) {
        json pins = json::object();
        for (const auto& [id, at] : m.pins(v)) pins[id] = vec(at);
        vs[v]["pins"] = std::move(pins);
    }
    for (const auto& [v, st] : m.views()) {
        if (st == ViewState{}) continue;
        const Camera& c = st.camera;
        vs[v]["camera"] = {{"target", vec(c.target)}, {"yaw", c.yaw}, {"pitch", c.pitch}, {"distance", c.distance}};
        json hidden = json::array();
        for (Kind k : st.filter.hidden) hidden.push_back(std::string(kind_name(k)));
        vs[v]["hidden"] = std::move(hidden);
    }
    json views = json::object();
    for (auto& [v, o] : vs) views[v] = std::move(o);
    root["views"] = std::move(views);

    // ensure_ascii off: user text is written as the UTF-8 it is (R7.4).
    return root.dump(2, ' ', false, json::error_handler_t::strict) + "\n";
}

// ── decode ──────────────────────────────────────────────────────────────────

LoadResult from_json(Map& m, const std::string& text) {
    Map::Loading load(m);
    m.reset();
    try {
        const json root = json::parse(text);
        if (!root.is_object()) bad("map.json is not an object");
        if (str_or(root, "format", "", "map") != "noodle") bad("not a Noodle map");
        const auto vit = root.find("version");
        if (vit == root.end()) bad("map: missing \"version\"");
        const json& ver = *vit;
        if (!ver.is_number_integer() || ver.get<long long>() < 1) bad("bad version");
        if (ver.get<long long>() > kFormatVersion)
            bad("made by a newer Noodle (format " + std::to_string(ver.get<long long>()) + ")");

        if (auto it = root.find("meta"); it != root.end()) {
            if (!it->is_object()) bad("meta is not an object");
            const std::string title = str_or(*it, "title", "", "meta");
            if (!title.empty()) m.put(key::title(), Record{MapTitle{title}});
            m.meta().created  = str_or(*it, "created", "", "meta");
            m.meta().modified = str_or(*it, "modified", "", "meta");
        }

        std::int64_t order = 1;
        const json& idea_list = *need(root, "ideas", json::value_t::array, "map");
        for (const auto& o : idea_list) {
            const std::string where = "idea " + std::to_string(order);
            if (!o.is_object()) bad(where + " is not an object");
            Idea i;
            i.id = id_of(o, "id", where);
            if (m.idea(i.id)) bad(where + ": duplicate id " + i.id);
            const auto k = kind_from(str_or(o, "kind", "part", where));
            if (!k) bad(where + ": unknown kind");
            i.kind = *k;
            if (auto it = o.find("kind_auto"); it != o.end()) {
                if (!it->is_boolean()) bad(where + ": kind_auto is not a boolean");
                i.kind_auto = it->get<bool>();
            }
            const auto s = shape_from(str_or(o, "shape", std::string(shape_name(default_shape(i.kind))), where));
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
                i.image = ImageRef{p};
            }
            i.container = id_of(o, "container", where, true);
            i.order     = order++;
            m.put(key::idea(i.id), Record{i});
        }

        const json& thread_list = *need(root, "threads", json::value_t::array, "map");
        for (const auto& o : thread_list) {
            const std::string where = "thread " + std::to_string(order);
            if (!o.is_object()) bad(where + " is not an object");
            Thread t;
            t.id = id_of(o, "id", where);
            if (m.thread(t.id)) bad(where + ": duplicate id " + t.id);
            t.a = id_of(o, "a", where);
            t.b = id_of(o, "b", where);
            if (auto it = o.find("weight"); it != o.end()) {
                if (!it->is_number()) bad(where + ": weight is not a number");
                t.weight = it->get<double>();
            }
            t.order = order++;
            m.put(key::thread(t.id), Record{t});
        }

        if (auto it = root.find("views"); it != root.end()) {
            if (!it->is_object()) bad("views is not an object");
            for (const auto& [v, o] : it->items()) {
                const std::string where = "view " + v;
                if (!o.is_object()) bad(where + " is not an object");
                if (auto p = o.find("pins"); p != o.end()) {
                    if (!p->is_object()) bad(where + ": pins is not an object");
                    for (const auto& [id, at] : p->items()) {
                        Vec3 pos;
                        if (!Ids::valid(id) || !vec_from(at, pos)) bad(where + ": bad pin " + id);
                        m.put(key::pin(v, id), Record{Pin{pos}});
                    }
                }
                ViewState st;
                if (auto c = o.find("camera"); c != o.end()) {
                    if (!c->is_object()) bad(where + ": camera is not an object");
                    if (auto t = c->find("target"); t != c->end() && !vec_from(*t, st.camera.target))
                        bad(where + ": camera target");
                    st.camera.yaw      = c->value("yaw", 0.0);
                    st.camera.pitch    = c->value("pitch", 0.0);
                    st.camera.distance = c->value("distance", 10.0);
                }
                if (auto h = o.find("hidden"); h != o.end()) {
                    if (!h->is_array()) bad(where + ": hidden is not an array");
                    for (const auto& n : *h) {
                        const auto k = n.is_string() ? kind_from(n.get<std::string>()) : std::nullopt;
                        if (!k) bad(where + ": unknown kind in hidden");
                        st.filter.hidden.insert(*k);
                    }
                }
                if (!(st == ViewState{})) m.view_mut(v) = st;
            }
        }

        m.set_focus(id_of(root, "focus", "map", true));
        if (const std::string why = m.validate(); !why.empty()) bad(why);
    } catch (const Bad& b) {
        m.reset();
        return {false, b.why};
    } catch (const json::exception& e) {
        m.reset();
        return {false, std::string("not valid JSON: ") + e.what()};
    }
    return {true, {}};
}

}  // namespace noodle::model::io
