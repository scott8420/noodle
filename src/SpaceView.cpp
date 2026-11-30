#include "SpaceView.hpp"
#include "ImageStore.hpp"
#include "BlockPaint.hpp"
#include "Log.hpp"
#include "model/SpaceWow.hpp"
#include "model/Verbs.hpp"

#include <gtkmm/settings.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

// SpaceView.cpp -- lifecycle: realize / unrealize, the scene, the glide, the
// mode, the focus, the selection (index: SpaceView.hpp).

namespace noodle {

namespace sp = model::space;
using model::Uuid;

namespace {
constexpr double kPxPerUnit = 100;   // a block's px (canvas size) -> world units
}

SpaceView::SpaceView(model::Map& map, model::MapJournal& journal)
    : m_map(map), m_journal(journal), m_editor(map, journal, "space.editor"), m_jump(map) {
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

    // M6: the shared editor (a popover on this view), the clocks, the switches.
    m_editor.set_parent(*this);
    m_editor.signal_done().connect([this] { grab_focus(); queue_render(); });
    // s009: the jump popover, on this view too.
    m_jump.set_parent(*this);
    m_jump.signal_picked().connect(sigc::mem_fun(*this, &SpaceView::jump_to));
    m_jump.signal_closed().connect([this] { grab_focus(); });
    m_t0 = g_get_monotonic_time();
    if (auto st = Gtk::Settings::get_default()) {
        m_animate = st->property_gtk_enable_animations().get_value();
        st->property_gtk_enable_animations().signal_changed().connect([this] {
            m_animate = Gtk::Settings::get_default()->property_gtk_enable_animations().get_value();
            if (m_animate) ensure_tick();
            queue_render();
        });
    }
    if (const char* g = std::getenv("NOODLE_GLOW"); g && std::strcmp(g, "0") == 0) m_glow_on = false;
}

SpaceView::~SpaceView() {
    if (m_rec) {   // s013: closing mid-recording -- stop the encoder, wait for it
        m_rec->poll.disconnect();
        m_rec->enc.cancel();
        if (m_rec->finisher.joinable()) m_rec->finisher.join();
        m_rec.reset();
    }
    if (m_tick) remove_tick_callback(m_tick);
    m_hint_timer.disconnect();
    m_editor.unparent();
    m_jump.unparent();
}

void SpaceView::size_allocate_vfunc(int w, int h, int baseline) {
    Gtk::GLArea::size_allocate_vfunc(w, h, baseline);
    if (m_editor.get_visible()) m_editor.present();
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
    if (m_rec) {   // s013: its target goes with the context
        if (m_rec->fbo) glDeleteFramebuffers(1, &m_rec->fbo);
        if (m_rec->tex) glDeleteTextures(1, &m_rec->tex);
        m_rec->fbo = m_rec->tex = 0;
    }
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
    m_members.clear();
    m_scope_at.reset();
    m_born.clear();
    m_editor.forget();
    m_hint.clear();
    m_hint_timer.disconnect();
    m_anchor.clear();                 // s009: a new map: nothing anchored, not flying
    m_anchor_at.reset();
    m_held.clear();
    if (m_flying) { m_flying = false; m_nav_changed.emit(); }
    if (!m_scope.empty()) {
        m_scope.clear();              // a new map starts at its top level
        m_scope_changed.emit();
    }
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
    set_anchor({});                   // s009: each mode has its own camera
    const model::Camera from = cam();
    m_mode = m;
    m_scene.reset();
    m_glide_next = true;
    m_glide_ms = 800;                 // Sphere <-> Rings: every block travels
    scene();
    // Each mode keeps its own camera (saved with the map); never used: fitted.
    // Inside a container the session camera re-fits it in the new mode.
    m_scope_at.reset();
    const model::Camera to = !m_scope.empty() || cam() == model::Camera{} ? fitted() : cam();
    m_need_fit[m == Mode::Rings ? 1 : 0] = false;
    cam() = from;
    tween_camera(to, 800);
    m_mode_changed.emit();
    queue_render();
}

void SpaceView::refocus(const Uuid& id) {
    if (id.empty() || !m_map.idea(id) || id == scene().focus) return;
    const Uuid old = scene().focus;
    m_map.set_focus(id);              // navigation, not a step (R4.5, model.md #3)
    m_scene.reset();
    m_glide_next = true;
    m_glide_ms = 900;                 // the wormhole: slower than an edit
    select({id});
    const auto& s = scene();          // follow_scope() moves an inside camera along
    model::Camera to = m_tween ? m_cam_to : cam();
    if (m_scope.empty()) {
        to.target = {};               // the new focus is the new centre
        // s007 (space.md #7): the layout turns the heaviest thread -- usually
        // the one back to the old core -- toward +z, the camera's side. Swing
        // round so the old core sits behind the new focus, a little aside.
        if (m_mode == Mode::Sphere)
            if (auto it = s.blocks.find(old); it != s.blocks.end()) to.yaw = sp::swing_yaw(it->second.at, to.yaw);
    } else {
        to = fitted();
    }
    tween_camera(to, 900);
    // s009: the camera now orbits the new focus -- it is the anchor.
    if (m_scope.empty()) {
        set_anchor(id);
        if (auto it = s.blocks.find(id); it != s.blocks.end()) m_anchor_at = it->second.at;
    } else {
        set_anchor({});
    }
    if (auto lg = log::get(log::Area::Space)) lg->info("refocus -> {}", m_map.idea(id)->title);
    m_focus_changed.emit();
    queue_render();
}

void SpaceView::focus_selected() {
    if (!m_sel.empty()) refocus(m_sel.front());
}

// ── M5: containers in space ─────────────────────────────────────────────────

std::vector<Uuid> SpaceView::scope_path() const { return sp::path(m_map, m_scope); }

void SpaceView::enter(const Uuid& container) {
    const auto* i = m_map.idea(container);
    if (!i || i->kind != model::Kind::Container || container == m_scope) return;
    if (!scene().blocks.contains(container)) return;
    set_scope(container, 750);
}

void SpaceView::leave() {
    if (m_scope.empty()) return;
    const auto* i = m_map.idea(m_scope);
    set_scope(i ? i->container : Uuid{}, 650);
}

void SpaceView::leave_to(const Uuid& to) {
    if (to == m_scope) { fit(); return; }
    set_scope(to, 650);
}

// Switch the scope and fly there. The camera we leave stays where it was (the
// map's saved one when leaving the top level); the one we arrive with starts
// from the current view, so the flight is continuous.
void SpaceView::set_scope(const Uuid& to, double ms) {
    const model::Camera from = cam();
    const bool was_top = m_scope.empty();
    set_anchor({});                   // s009: anchor_on() sets it again after a jump in
    m_scope = to;
    m_scope_at.reset();
    scene();
    model::Camera dest;
    if (m_scope.empty()) {
        dest = cam();                 // back to the whole-map view as it was saved
        if (dest == model::Camera{}) dest = fitted();
    } else {
        if (was_top) m_scope_cam = from;
        dest = fitted();
        if (auto f = m_scene->blocks.find(m_scope); f != m_scene->blocks.end()) m_scope_at = f->second.at;
    }
    cam() = from;
    tween_camera(dest, ms);
    std::erase_if(m_sel, [this](const Uuid& id) { return !sp::inside(m_map, id, m_scope); });
    if (auto lg = log::get(log::Area::Space))
        lg->info("scope -> {}", m_scope.empty() ? std::string("the whole map") : m_map.idea(m_scope)->title);
    m_scope_changed.emit();
    queue_render();
}

// After a re-arrange (an edit, a refocus, a mode switch) the container we are
// inside may have moved, or gone: glide the camera along, or climb out.
void SpaceView::follow_scope() {
    if (m_scope.empty()) return;
    const auto* i = m_map.idea(m_scope);
    Uuid up = m_scope;
    while (!up.empty() && (!m_map.idea(up) || m_map.idea(up)->kind != model::Kind::Container || !m_scene->blocks.contains(up)))
        up = m_map.idea(up) ? m_map.idea(up)->container : Uuid{};
    if (up != m_scope || !i) {
        // Deleted, no longer a container, or filtered out: the nearest level that is left.
        const model::Camera from = cam();
        m_scope = up;
        m_scope_at.reset();
        const model::Camera dest = m_scope.empty() ? cam() : fitted();
        cam() = from;
        tween_camera(dest, 650);
        m_scope_changed.emit();
        if (m_scope.empty()) return;
    }
    const model::Vec3 now = m_scene->blocks.at(m_scope).at;
    if (m_scope_at && !(*m_scope_at == now)) {
        const model::Vec3 d{now.x - m_scope_at->x, now.y - m_scope_at->y, now.z - m_scope_at->z};
        auto shift = [&d](model::Vec3& v) { v.x += d.x; v.y += d.y; v.z += d.z; };
        if (m_tween) {
            shift(m_cam_to.target);
        } else {
            model::Camera to = cam();
            shift(to.target);
            tween_camera(to, m_glide_ms);
        }
    }
    m_scope_at = now;
}

void SpaceView::delete_selection() {
    if (m_sel.empty()) return;
    if (!model::verbs::delete_ideas(m_journal, m_map, m_sel)) return;
    if (!m_editor.idea().empty() && !m_map.idea(m_editor.idea())) m_editor.forget();
    m_hint.clear();
    select({});
    m_journal.reselect({});
    if (auto lg = log::get(log::Area::Shell)) lg->info("space: delete -> {}", m_journal.undo_label());
}

// ── the scene + the glide ───────────────────────────────────────────────────

sp::Size SpaceView::measure(const model::Idea& i) {
    const std::string key = std::string(model::shape_name(i.shape)) + "|" +
                            std::string(model::kind_name(i.kind)) + "|" + i.title + "|" + images().key(i);
    if (auto it = m_sizes.find(key); it != m_sizes.end()) return it->second;
    auto lay = create_pango_layout(i.title.empty() ? Glib::ustring("Untitled") : Glib::ustring(i.title));
    paint::style_title(lay, i);
    const auto px = paint::block_size(lay, i.shape, images().thumb(i));   // s014: with its picture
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
    // blooms out of its parent (M6, R6.2): it starts where its nearest
    // neighbour toward the focus was painted, small, and opens out as it goes.
    std::map<Uuid, model::Vec3> from;
    std::set<Uuid> born;
    if (m_glide_next && !m_shown.empty())
        for (const auto& [id, b] : m_scene->blocks) {
            auto it = m_shown.find(id);
            model::Vec3 start;
            if (it != m_shown.end()) {
                start = it->second;
            } else {
                const Uuid parent = sp::bloom_parent(m_map, *m_scene, id);
                if (auto p = m_shown.find(parent); p != m_shown.end()) start = p->second;
                else if (auto q = m_scene->blocks.find(parent); q != m_scene->blocks.end()) start = q->second.at;
                born.insert(id);
            }
            if (!(start == b.at)) from[id] = start;
        }
    m_from = std::move(from);
    m_born = std::move(born);
    m_glide_next = true;
    if (!m_from.empty()) {
        m_glide_t0 = g_get_monotonic_time();
        ensure_tick();
    }
    std::erase_if(m_sel, [this](const Uuid& id) { return !m_scene->blocks.contains(id); });
    if (!m_scene->blocks.contains(m_hover)) m_hover.clear();
    follow_scope();
    follow_anchor();                  // s009
    return *m_scene;
}

// M6: a glide goes around the focus (or the scope you are in), not through
// it, and settles -- out fast, a touch past, back to rest (R6.2).
model::Vec3 SpaceView::painted(const Uuid& id) const {
    const auto& b = m_scene->blocks.at(id);
    auto it = m_from.find(id);
    if (it == m_from.end()) return b.at;
    return sp::orbit_path(it->second, b.at, glide_centre(), sp::settle(glide_t()));
}

double SpaceView::glide_t() const {
    return std::clamp((g_get_monotonic_time() - m_glide_t0) / 1000.0 / m_glide_ms, 0.0, 1.0);
}

model::Vec3 SpaceView::glide_centre() const {
    if (!m_scope.empty() && m_scene)
        if (auto it = m_scene->blocks.find(m_scope); it != m_scene->blocks.end()) return it->second.at;
    return {};   // the top level's focus sits at the origin
}

double SpaceView::born(const Uuid& id) const {
    if (m_from.empty() || !m_born.contains(id)) return 1;
    return sp::bloom_size(glide_t());
}

double SpaceView::seconds() const {
    // s013: a video's clock is its frame count, so the drift and the pulse
    // move at the video's pace however long a frame takes to make.
    if (m_rec) return m_rec->frame / double(std::max(1, m_rec->fps));
    return (g_get_monotonic_time() - m_t0) / 1e6;
}

model::Vec3 SpaceView::drawn(const Uuid& id) const {
    const model::Vec3 p = painted(id);
    if (!m_animate) return p;
    // The idle float (R6.2): what is held or pointed at keeps still.
    if (id == m_hover || std::find(m_sel.begin(), m_sel.end(), id) != m_sel.end()) return p;
    const auto d = sp::drift(id, seconds(), m_scene->blocks.at(id).container ? sp::kDriftAmplitude * 0.5 : sp::kDriftAmplitude);
    return {p.x + d.x, p.y + d.y, p.z + d.z};
}

// ── M6: editing in Space ────────────────────────────────────────────────────

void SpaceView::add_linked() {
    if (m_sel.empty()) { add_free(); return; }
    // Off the first selected idea, a thread back to it (R1.6); no position:
    // nothing is placed by hand in 3D, the layout finds it a spot, and it
    // blooms out of its parent. The canvas places it the same way (unpinned).
    const Uuid id = model::verbs::add_idea(m_journal, m_map, {.title = "New idea", .from = m_sel.front()});
    if (!id.empty()) after_add(id);
}

void SpaceView::add_free() {
    model::verbs::NewIdea n{.title = "New idea"};
    if (!m_scope.empty()) n.container = m_scope;   // inside the container you are in
    const Uuid id = model::verbs::add_idea(m_journal, m_map, n);
    if (!id.empty()) after_add(id);
}

void SpaceView::after_add(const Uuid& id) {
    select({id});
    m_journal.reselect(selection_keys());
    const auto& s = scene();
    if (auto it = s.blocks.find(id); it != s.blocks.end()) {
        const auto r = screen_box(id, it->second.at);   // where it lands, not where it is mid-bloom
        m_hint.clear();
        m_editor.open(id, Gdk::Rectangle(int(r.x), int(r.y), std::max(1, int(r.w)), std::max(1, int(r.h))));
    }
    if (auto lg = log::get(log::Area::Shell)) lg->info("space: {}", m_journal.undo_label());
}

void SpaceView::edit_selection() {
    if (m_sel.size() != 1) return;
    const auto& s = scene();
    auto it = s.blocks.find(m_sel.front());
    if (it == s.blocks.end()) return;
    const auto r = screen_box(it->first, drawn(it->first));
    m_hint.clear();
    m_hint_timer.disconnect();
    m_editor.open(it->first, Gdk::Rectangle(int(r.x), int(r.y), std::max(1, int(r.w)), std::max(1, int(r.h))));
    queue_render();
}

// Tidy in Space (R5.3, R6.2): 3D has no hand positions to forget, so there is
// nothing to undo -- it is the settling alone. Every block is lifted a little
// out and turned back along its orbit, then settles into place.
void SpaceView::tidy() {
    const auto& s = scene();
    if (s.blocks.empty()) return;
    const model::Vec3 c = glide_centre();
    std::map<Uuid, model::Vec3> now;   // where each is painted before the settle starts
    for (const auto& [id, b] : s.blocks) now[id] = painted(id);
    m_from.clear();
    m_born.clear();
    const double turn = 0.55;
    for (const auto& [id, b] : s.blocks) {
        const model::Vec3 p = now[id];
        const double x = p.x - c.x, z = p.z - c.z;
        const model::Vec3 lifted{c.x + 1.25 * (x * std::cos(turn) - z * std::sin(turn)), c.y + 1.25 * (p.y - c.y),
                                 c.z + 1.25 * (x * std::sin(turn) + z * std::cos(turn))};
        if (!(lifted == b.at)) m_from[id] = lifted;
    }
    m_glide_ms = 1300;
    m_glide_t0 = g_get_monotonic_time();
    ensure_tick();
    if (auto lg = log::get(log::Area::Space)) lg->info("tidy: settle {} blocks", m_from.size());
    queue_render();
}

void SpaceView::ensure_tick() {
    if (!m_tick) m_tick = add_tick_callback(sigc::mem_fun(*this, &SpaceView::on_tick));
}

bool SpaceView::on_tick(const Glib::RefPtr<Gdk::FrameClock>&) {
    const gint64 now = g_get_monotonic_time();
    bool busy = false;
    if (!m_from.empty()) {
        if ((now - m_glide_t0) / 1000.0 >= m_glide_ms) { m_from.clear(); m_born.clear(); }
        else busy = true;
    }
    // M6: the idle drift and the select pulse keep the clock running while
    // Space is on screen (the frame clock stops by itself when it is not).
    if (m_animate && m_gl_ok && m_scene && !m_scene->blocks.empty()) busy = true;
    // s009: flying -- held keys move the eye.
    if (m_flying && !m_held.empty()) {
        const double dt = std::clamp((now - m_fly_t) / 1e6, 0.0, 0.1);
        m_fly_t = now;
        if (fly_tick(dt)) busy = true;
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
