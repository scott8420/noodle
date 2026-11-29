#include "SpaceView.hpp"
#include "BlockPaint.hpp"
#include "Log.hpp"

#include <algorithm>

// SpaceView.cpp -- lifecycle: realize / unrealize, the scene, the glide, the
// mode, the focus, the selection (index: SpaceView.hpp).

namespace noodle {

namespace sp = model::space;
using model::Uuid;

namespace {
constexpr double kPxPerUnit = 100;   // a block's px (canvas size) -> world units
}

SpaceView::SpaceView(model::Map& map, model::MapJournal& journal) : m_map(map), m_journal(journal) {
    set_name("space.view");
    set_hexpand(true);
    set_vexpand(true);
    set_focusable(true);
    set_can_focus(true);
    set_auto_render(true);
    set_has_depth_buffer(false);      // painter's order: everything is translucent
    set_required_version(3, 3);       // GLES contexts ignore this and give 3.x (shaders adapt)
    signal_realize().connect(sigc::mem_fun(*this, &SpaceView::on_gl_realize));
    signal_unrealize().connect(sigc::mem_fun(*this, &SpaceView::on_gl_unrealize), false);   // before the context goes
    signal_render().connect(sigc::mem_fun(*this, &SpaceView::on_render_gl), false);
    build_input();
}

SpaceView::~SpaceView() {
    if (m_tick) remove_tick_callback(m_tick);
}

// ── realize / unrealize ─────────────────────────────────────────────────────

void SpaceView::on_gl_realize() {
    make_current();
    try {
        throw_if_error();
    } catch (const Glib::Error& e) {
        if (auto lg = log::get(log::Area::Space)) lg->error("no GL context: {}", e.what());
        m_gl_ok = false;
        return;
    }
    m_es = get_context() && get_context()->get_use_es();
    m_gl_ok = build_programs();
    if (auto lg = log::get(log::Area::Space)) {
        int maj = 0, min = 0;
        if (get_context()) get_context()->get_version(maj, min);
        lg->info("realized: {} {}.{}, programs {}", m_es ? "GLES" : "GL", maj, min, m_gl_ok ? "ok" : "FAILED");
    }
}

void SpaceView::on_gl_unrealize() {
    make_current();
    try { throw_if_error(); } catch (const Glib::Error&) { return; }
    drop_faces();
    free_gl();
    m_gl_ok = false;
}

// ── the Shell's side ────────────────────────────────────────────────────────

void SpaceView::map_changed() {
    m_scene.reset();
    m_glide_next = true;
    m_glide_ms = 600;
    queue_render();
}

void SpaceView::map_replaced() {
    m_scene.reset();
    m_shown.clear();
    m_from.clear();
    m_glide_next = false;   // a new map appears where it is
    m_sel.clear();
    m_hover.clear();
    m_sizes.clear();
    m_drag = Drag::None;
    m_tween = false;
    m_need_fit[0] = m_need_fit[1] = true;
    queue_render();
}

std::vector<std::string> SpaceView::selection_keys() const {
    std::vector<std::string> k;
    for (const auto& id : m_sel) k.push_back(model::key::idea(id));
    return k;
}

void SpaceView::apply_keys(const std::vector<std::string>& keys) {
    std::vector<Uuid> ids;
    for (const auto& k : keys)
        if (k.rfind("i:", 0) == 0 && m_map.idea(k.substr(2))) ids.push_back(k.substr(2));
    select(std::move(ids));
}

void SpaceView::select(std::vector<Uuid> ids) {
    m_sel = std::move(ids);
    queue_render();
}

void SpaceView::set_mode(Mode m) {
    if (m == m_mode) return;
    const model::Camera from = cam();
    m_mode = m;
    m_scene.reset();
    m_glide_next = true;
    m_glide_ms = 800;                 // Sphere <-> Rings: every block travels
    scene();
    // Each mode keeps its own camera (saved with the map); never used: fitted.
    const model::Camera to = cam() == model::Camera{} ? fitted() : cam();
    m_need_fit[m == Mode::Rings ? 1 : 0] = false;
    cam() = from;
    tween_camera(to, 800);
    m_mode_changed.emit();
    queue_render();
}

void SpaceView::refocus(const Uuid& id) {
    if (id.empty() || !m_map.idea(id) || id == scene().focus) return;
    m_map.set_focus(id);              // navigation, not a step (R4.5, model.md #3)
    m_scene.reset();
    m_glide_next = true;
    m_glide_ms = 900;                 // the wormhole: slower than an edit
    select({id});
    model::Camera to = cam();
    to.target = {};                   // the new focus is the new centre
    tween_camera(to, 900);
    if (auto lg = log::get(log::Area::Space)) lg->info("refocus -> {}", m_map.idea(id)->title);
    m_focus_changed.emit();
    queue_render();
}

void SpaceView::focus_selected() {
    if (!m_sel.empty()) refocus(m_sel.front());
}

// ── the scene + the glide ───────────────────────────────────────────────────

sp::Size SpaceView::measure(const model::Idea& i) {
    const std::string key = std::string(model::shape_name(i.shape)) + "|" +
                            std::string(model::kind_name(i.kind)) + "|" + i.title;
    if (auto it = m_sizes.find(key); it != m_sizes.end()) return it->second;
    auto lay = create_pango_layout(i.title.empty() ? Glib::ustring("Untitled") : Glib::ustring(i.title));
    paint::style_title(lay, i);
    const auto px = paint::block_size(lay, i.shape);
    const sp::Size s{px.w / kPxPerUnit, px.h / kPxPerUnit};
    m_sizes[key] = s;
    return s;
}

const sp::Scene& SpaceView::scene() {
    if (m_scene) return *m_scene;
    m_scene = sp::arrange(m_map, m_mode, [this](const model::Idea& i) { return measure(i); });
    if (auto lg = log::get(log::Area::Space))
        lg->debug("arranged: {} blocks around {}", m_scene->blocks.size(),
                  m_map.idea(m_scene->focus) ? m_map.idea(m_scene->focus)->title : std::string("nothing"));
    // Anything already on screen glides from where it was painted; a new idea
    // grows out of the centre (R6.2: new ideas bloom outward).
    std::map<Uuid, model::Vec3> from;
    if (m_glide_next && !m_shown.empty())
        for (const auto& [id, b] : m_scene->blocks) {
            auto it = m_shown.find(id);
            const model::Vec3 start = it != m_shown.end() ? it->second : model::Vec3{};
            if (!(start == b.at)) from[id] = start;
        }
    m_from = std::move(from);
    m_glide_next = true;
    if (!m_from.empty()) {
        m_glide_t0 = g_get_monotonic_time();
        ensure_tick();
    }
    std::erase_if(m_sel, [this](const Uuid& id) { return !m_scene->blocks.contains(id); });
    if (!m_scene->blocks.contains(m_hover)) m_hover.clear();
    return *m_scene;
}

model::Vec3 SpaceView::painted(const Uuid& id) const {
    const auto& b = m_scene->blocks.at(id);
    auto it = m_from.find(id);
    if (it == m_from.end()) return b.at;
    const double t = (g_get_monotonic_time() - m_glide_t0) / 1000.0 / m_glide_ms;
    return sp::lerp(it->second, b.at, sp::ease(t));
}

void SpaceView::ensure_tick() {
    if (!m_tick) m_tick = add_tick_callback(sigc::mem_fun(*this, &SpaceView::on_tick));
}

bool SpaceView::on_tick(const Glib::RefPtr<Gdk::FrameClock>&) {
    const gint64 now = g_get_monotonic_time();
    bool busy = false;
    if (!m_from.empty()) {
        if ((now - m_glide_t0) / 1000.0 >= m_glide_ms) m_from.clear();
        else busy = true;
    }
    if (m_tween) {
        const double t = sp::ease((now - m_tween_t0) / 1000.0 / m_tween_ms);
        model::Camera& c = cam();
        c.target   = sp::lerp(m_cam_from.target, m_cam_to.target, t);
        c.yaw      = m_cam_from.yaw + (m_cam_to.yaw - m_cam_from.yaw) * t;
        c.pitch    = m_cam_from.pitch + (m_cam_to.pitch - m_cam_from.pitch) * t;
        c.distance = m_cam_from.distance + (m_cam_to.distance - m_cam_from.distance) * t;
        if (t >= 1) m_tween = false;
        else busy = true;
    }
    queue_render();
    if (!busy) m_tick = 0;
    return busy;
}

}  // namespace noodle
