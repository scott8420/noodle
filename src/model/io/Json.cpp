#include "model/io/Json.hpp"

#include "noodlefmt/noodlefmt.hpp"

// Json.cpp -- s013 (M9): a thin call into libs/noodlefmt, the one
// implementation of the map.json schema (ARCHITECTURE "Folio"; CANON: a pump
// must be the only path). This file only moves values between the model's
// Map and noodlefmt's plain Map; every rule about the text is noodlefmt's.

namespace noodle::model::io {

namespace nf = noodlefmt;

namespace {
nf::Vec3 to_nf(const Vec3& v) { return {v.x, v.y, v.z}; }
Vec3 from_nf(const nf::Vec3& v) { return {v.x, v.y, v.z}; }
// The two enum sets share their names (the file's words): map across by name,
// so neither side depends on the other's numbering.
nf::Kind  to_nf(Kind k)  { return *nf::kind_from(kind_name(k)); }
nf::Shape to_nf(Shape s) { return *nf::shape_from(shape_name(s)); }
Kind  from_nf(nf::Kind k)  { return *kind_from(nf::name(k)); }
Shape from_nf(nf::Shape s) { return *shape_from(nf::name(s)); }
}  // namespace

nf::Map to_format(const Map& m) {
    nf::Map f;
    f.meta  = {m.title(), m.meta().created, m.meta().modified};
    f.focus = m.focus();
    for (const Idea* i : m.ideas()) {
        nf::Idea o;
        o.id        = i->id;
        o.kind      = to_nf(i->kind);
        o.kind_auto = i->kind_auto;
        o.shape     = to_nf(i->shape);
        o.title     = i->title;
        o.notes     = i->notes;
        if (i->colour) o.colour = nf::Colour{i->colour->r, i->colour->g, i->colour->b, i->colour->a};
        if (i->image) o.image = i->image->path;
        o.container = i->container;
        f.ideas.push_back(std::move(o));
    }
    for (const Thread* t : m.threads()) f.threads.push_back({t->id, t->a, t->b, t->weight});
    // Every view that has pins or a non-default state.
    for (const auto& v : m.pinned_views())
        for (const auto& [id, at] : m.pins(v)) f.views[v].pins[id] = to_nf(at);
    for (const auto& [v, st] : m.views()) {
        if (st == ViewState{}) continue;
        const Camera& c = st.camera;
        nf::View& o = f.views[v];
        o.camera = nf::Camera{to_nf(c.target), c.yaw, c.pitch, c.distance};
        std::vector<nf::Kind> hidden;
        for (Kind k : st.filter.hidden) hidden.push_back(to_nf(k));
        o.hidden = std::move(hidden);
    }
    return f;
}

std::string to_json(const Map& m) { return nf::write(to_format(m)); }

LoadResult from_json(Map& m, const std::string& text) {
    Map::Loading load(m);
    m.reset();
    nf::Map f;
    if (const nf::Result r = nf::parse(text, f); !r) return {false, r.error};

    if (!f.meta.title.empty()) m.put(key::title(), Record{MapTitle{f.meta.title}});
    m.meta().created  = f.meta.created;
    m.meta().modified = f.meta.modified;
    std::int64_t order = 1;
    for (const nf::Idea& o : f.ideas) {
        Idea i;
        i.id        = o.id;
        i.kind      = from_nf(o.kind);
        i.kind_auto = o.kind_auto;
        i.shape     = from_nf(o.shape);
        i.title     = o.title;
        i.notes     = o.notes;
        if (o.colour) i.colour = Colour{o.colour->r, o.colour->g, o.colour->b, o.colour->a};
        if (!o.image.empty()) i.image = ImageRef{o.image};
        i.container = o.container;
        i.order     = order++;
        m.put(key::idea(i.id), Record{i});
    }
    for (const nf::Thread& o : f.threads) {
        Thread t;
        t.id = o.id;
        t.a = o.a;
        t.b = o.b;
        t.weight = o.weight;
        t.order = order++;
        m.put(key::thread(t.id), Record{t});
    }
    for (const auto& [v, o] : f.views) {
        for (const auto& [id, at] : o.pins) m.put(key::pin(v, id), Record{Pin{from_nf(at)}});
        ViewState st;
        if (o.camera) st.camera = Camera{from_nf(o.camera->target), o.camera->yaw, o.camera->pitch, o.camera->distance};
        if (o.hidden) for (nf::Kind k : *o.hidden) st.filter.hidden.insert(from_nf(k));
        if (!(st == ViewState{})) m.view_mut(v) = st;
    }
    m.set_focus(f.focus);
    if (const std::string why = m.validate(); !why.empty()) {
        m.reset();
        return {false, why};
    }
    return {true, {}};
}

}  // namespace noodle::model::io
