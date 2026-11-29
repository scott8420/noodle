#include "SpaceView.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

// SpaceView_camera.cpp -- the orbit camera (index: SpaceView.hpp). Its state
// is the map's per-view Camera (target, yaw, pitch, distance): saved with the
// map, never undone (R9.1). The maths of where the eye is lives in
// model::space (selftested); this file turns it into matrices and moves it.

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

}  // namespace noodle
