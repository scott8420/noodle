#include "SpaceView.hpp"
#include "Log.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

// SpaceView_camera.cpp -- the orbit camera (index: SpaceView.hpp). Its state
// is the map's per-view Camera (target, yaw, pitch, distance): saved with the
// map, never undone (R9.1). The maths of where the eye is lives in
// model::space (selftested); this file turns it into matrices and moves it.
//
// s009: navigation. The anchor (the idea the camera orbits, followed when the
// map re-forms), the axis snap, looking around and flying (SpaceNav.hpp has
// the numbers). None of it is saved past the camera itself, none is a step.

namespace noodle {

namespace sp = model::space;

namespace {
constexpr float kFovY = glm::radians(45.0f);
glm::vec3 g(const model::Vec3& v) { return {float(v.x), float(v.y), float(v.z)}; }
}

// Inside a container (M5) the camera is the session's own, so the map's saved
// camera stays the whole-map view and climbing out flies back to it.
model::Camera& SpaceView::cam() { return m_scope.empty() ? m_map.view_mut(sp::view_of(m_mode)).camera : m_scope_cam; }
const model::Camera& SpaceView::cam() const { return m_scope.empty() ? m_map.view(sp::view_of(m_mode)).camera : m_scope_cam; }

model::Camera SpaceView::default_camera(Mode m) {
    model::Camera c;
    // A slight turn, so a sphere reads as a sphere; Rings look down the tunnel
    // from above and to the side, so the rings don't stack edge-on.
    c.yaw = m == Mode::Rings ? 0.55 : -0.35;
    c.pitch = m == Mode::Rings ? 0.42 : 0.28;
    c.distance = 14;
    return c;
}

double SpaceView::aspect() const {
    return std::max(get_width(), 1) / double(std::max(get_height(), 1));
}

glm::mat4 SpaceView::view_proj() const {
    const auto& c = cam();
    const glm::vec3 eye = g(sp::eye(c)), target = g(c.target);
    const float far = float(c.distance + (m_scene ? m_scene->radius : 10) * 3 + 50);
    const float near = std::max(0.05f, float(c.distance) * 0.02f);
    return glm::perspective(kFovY, float(aspect()), near, far) * glm::lookAt(eye, target, glm::vec3(0, 1, 0));
}

void SpaceView::orbit(double dyaw, double dpitch) {
    stop_tween();
    auto& c = cam();
    c.yaw = std::remainder(c.yaw + dyaw, 2 * M_PI);
    c.pitch = std::clamp(c.pitch + dpitch, -sp::kMaxPitch, sp::kMaxPitch);
    queue_render();
}

void SpaceView::dolly(double factor) {
    stop_tween();
    auto& c = cam();
    c.distance = std::clamp(c.distance * factor, sp::kMinDistance, sp::kMaxDistance);
    queue_render();
}

// Move the target in the camera's own plane, so the point under the pointer
// stays under it (at the target's depth).
void SpaceView::pan(double dx_px, double dy_px) {
    stop_tween();
    set_anchor({});                   // s009: the target leaves the idea
    auto& c = cam();
    const auto b = sp::basis(c);
    const double per_px = 2 * c.distance * std::tan(kFovY / 2) / std::max(get_height(), 1);
    c.target.x += (-b.right.x * dx_px + b.up.x * dy_px) * per_px;
    c.target.y += (-b.right.y * dx_px + b.up.y * dy_px) * per_px;
    c.target.z += (-b.right.z * dx_px + b.up.z * dy_px) * per_px;
    queue_render();
}

model::Camera SpaceView::fitted() const {
    model::Camera c = cam();
    if (c == model::Camera{}) c = default_camera(m_mode);
    if (!m_scope.empty() && m_scene) {
        // Inside a container: its frame fills the view (R3.5).
        const auto f = sp::frame(m_map, *m_scene, m_scope);
        c.target = f.centre;
        c.distance = sp::fit_distance(f.radius, kFovY, aspect());
        return c;
    }
    const double r = m_scene ? m_scene->radius : 5;
    c.target = {};
    if (m_mode == Mode::Rings && m_scene) {
        // The tunnel's middle, not its mouth: rings go back along -z.
        double zmin = 0;
        for (const auto& [id, b] : m_scene->blocks) zmin = std::min(zmin, b.at.z);
        c.target.z = zmin / 2;
        c.distance = sp::fit_distance(std::hypot(r, zmin / 2), kFovY, aspect());
    } else {
        c.distance = sp::fit_distance(r, kFovY, aspect());
    }
    return c;
}

void SpaceView::fit() {
    if (!m_scene) scene();
    set_anchor({});
    tween_camera(fitted(), 450);
}

void SpaceView::zoom_step(double factor) {
    dolly(1 / factor);
}

void SpaceView::tween_camera(const model::Camera& to, double ms) {
    m_cam_from = cam();
    m_cam_to = to;
    // Turn the short way round.
    m_cam_to.yaw = m_cam_from.yaw + std::remainder(to.yaw - m_cam_from.yaw, 2 * M_PI);
    m_tween_t0 = g_get_monotonic_time();
    m_tween_ms = ms;
    m_tween = true;
    ensure_tick();
    queue_render();
}

void SpaceView::stop_tween() {
    m_tween = false;
}

// ── s009: navigation ────────────────────────────────────────────────────────

sp::Basis SpaceView::camera_basis() const { return sp::basis(cam()); }

void SpaceView::set_anchor(const model::Uuid& id) {
    if (id == m_anchor) return;
    m_anchor = id;
    m_anchor_at.reset();
    m_nav_changed.emit();
}

// The gizmo: look along an axis at what you orbit. Clicking the end you
// already look from turns you round (sp::snap).
void SpaceView::snap_to_axis(int axis, int sign) {
    if (!m_scene) scene();
    const model::Camera from = m_tween ? m_cam_to : cam();
    tween_camera(sp::snap(from, axis, sign), 550);
    if (auto lg = log::get(log::Area::Space)) lg->info("snap -> {}{}", sign > 0 ? '+' : '-', "XYZ"[axis]);
}

// Fly the target to the idea and orbit it from a sensible distance. The map
// stays as it is (unlike Enter / double-click, which re-form it round the
// idea). Selects it, so the arrows hop on from here.
void SpaceView::anchor_on(const model::Uuid& id) {
    if (!m_map.idea(id)) return;
    const auto& s = scene();
    auto it = s.blocks.find(id);
    if (it == s.blocks.end()) return;   // filtered out
    if (m_flying) set_flying(false);
    model::Camera to = m_tween ? m_cam_to : cam();
    to.target = it->second.at;
    to.distance = sp::anchor_distance(to.distance, it->second.radius());
    tween_camera(to, 650);
    set_anchor(id);
    m_anchor_at = it->second.at;
    m_hint.clear();                   // what was under the pointer is about to move
    m_hint_timer.disconnect();
    m_hover.clear();
    select({id});
    if (auto lg = log::get(log::Area::Space)) lg->info("anchor -> {}", m_map.idea(id)->title);
}

void SpaceView::anchor_selected() {
    if (!m_sel.empty()) anchor_on(m_sel.front());
}

// After a re-arrange the anchor may have moved: keep orbiting it. Gone (or
// filtered out): nothing is anchored any more.
void SpaceView::follow_anchor() {
    if (m_anchor.empty() || !m_scene) return;
    auto it = m_scene->blocks.find(m_anchor);
    if (it == m_scene->blocks.end()) { set_anchor({}); return; }
    const model::Vec3 now = it->second.at;
    if (m_anchor_at && *m_anchor_at == now) return;
    if (m_anchor_at) {
        if (m_tween) {
            m_cam_to.target = now;
        } else {
            model::Camera to = cam();
            to.target = now;
            tween_camera(to, m_glide_ms);
        }
    }
    m_anchor_at = now;
}

void SpaceView::look_around(double dyaw, double dpitch) {
    stop_tween();
    cam() = sp::look(cam(), dyaw, dpitch);
    set_anchor({});
    queue_render();
}

// Fly: the eye moves freely. Going in pulls the target close in front of the
// eye (the eye stays put), so the near plane is small enough to pass among
// the ideas and turning your head turns about where you stand.
void SpaceView::set_flying(bool on) {
    if (on == m_flying) return;
    m_flying = on;
    m_held.clear();
    if (on) {
        stop_tween();
        set_anchor({});
        auto& c = cam();
        const double d = std::clamp(c.distance, sp::kMinDistance, 3.0);
        const auto f = sp::basis(c).forward;
        const double k = c.distance - d;
        c.target = {c.target.x - f.x * k, c.target.y - f.y * k, c.target.z - f.z * k};
        c.distance = d;
    }
    if (auto lg = log::get(log::Area::Space)) lg->info("fly {}", on ? "on" : "off");
    m_nav_changed.emit();
    queue_render();
}

bool SpaceView::fly_tick(double dt) {
    if (!m_flying || m_held.empty()) return false;
    double f = 0, r = 0, u = 0;
    if (m_held.contains(GDK_KEY_w)) f += 1;
    if (m_held.contains(GDK_KEY_s)) f -= 1;
    if (m_held.contains(GDK_KEY_d)) r += 1;
    if (m_held.contains(GDK_KEY_a)) r -= 1;
    if (m_held.contains(GDK_KEY_e)) u += 1;
    if (m_held.contains(GDK_KEY_q)) u -= 1;
    if (f == 0 && r == 0 && u == 0) return false;
    const double v = sp::fly_speed(m_scene ? m_scene->radius : 5) * (m_held.contains(GDK_KEY_Shift_L) ? 3 : 1) * dt;
    stop_tween();
    cam() = sp::fly(cam(), f * v, r * v, u * v);
    queue_render();
    return true;
}

SpaceView::NavState SpaceView::nav_state() {
    NavState n;
    n.flying = m_flying;
    const auto& s = scene();
    const auto& c = cam();
    model::Vec3 at = c.target;
    model::Uuid who = m_anchor;
    n.anchored = !who.empty();
    auto close = [](const model::Vec3& a, const model::Vec3& b) {
        return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z) < 0.05;
    };
    if (m_flying) {
        // Flying: the target just ahead means nothing -- say where you are
        // from the centre of what you are in (the focus, or the container).
        who = m_scope.empty() ? s.focus : m_scope;
    } else if (who.empty()) {
        // Not anchored: still orbiting the scope's centre or the focus?
        const model::Uuid guess = m_scope.empty() ? s.focus : m_scope;
        if (auto it = s.blocks.find(guess); it != s.blocks.end() && close(it->second.at, c.target)) who = guess;
    }
    if (auto it = s.blocks.find(who); it != s.blocks.end()) {
        at = it->second.at;
        n.anchor_container = it->second.container;
        n.anchor_id = who;
        const auto* i = m_map.idea(who);
        n.anchor_title = i && !i->title.empty() ? i->title : std::string("Untitled");
    } else {
        who.clear();
    }
    n.where = sp::where(m_map, s, sp::eye(c), at, who);
    if (const auto* i = m_map.idea(n.where.inside)) n.inside_title = i->title.empty() ? "Untitled" : i->title;
    if (const auto* i = m_map.idea(m_scope)) n.scope_title = i->title.empty() ? "Untitled" : i->title;
    return n;
}

}  // namespace noodle
