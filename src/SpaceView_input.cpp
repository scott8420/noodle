#include "SpaceView.hpp"
#include "Log.hpp"

#include <glm/gtc/matrix_inverse.hpp>
#include <gtkmm/eventcontrollerfocus.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/eventcontrollermotion.h>
#include <gtkmm/eventcontrollerscroll.h>
#include <gtkmm/gestureclick.h>
#include <gtkmm/gesturedrag.h>
#include <glibmm/main.h>

#include <cmath>

// SpaceView_input.cpp -- pointer, keys, picking (index: SpaceView.hpp).
//
//   left drag            orbit the focus (the s005 Pan tool's job, in 3D)
//   middle / right drag  pan the target in the camera's plane
//   scroll               dolly in / out
//   click                select (Ctrl / Shift: add or remove); empty: clear
//   double-click         an idea: bring it to the centre (the wormhole, R4.5);
//                        a container: fly inside it (M5, R3.5);
//                        empty space: fit
//   scroll out           inside a container, far enough out: up a level
//   keys                 Home fit, + / - dolly, arrows orbit, Enter refocus,
//                        S / R Sphere / Rings, Esc clear the selection (none
//                        selected: up a level), Backspace up a level,
//                        Delete delete the selection (one step)
//   M6 (s008)            Tab a new idea off the selection, N a new idea (in
//                        the container you are in), F2 edit the selected idea
//                        -- the canvas's editor; rest on an idea: its hint card
//   s009                 Arrows hop to the nearest idea that way on screen and
//                        anchor on it (Shift+arrows: orbit, as before); A
//                        anchors on the selection; Ctrl+F, /, J jump to an
//                        idea by name; F flies: W A S D move, Q / E down / up,
//                        Shift faster, a left drag or the arrows look round,
//                        scroll moves forward / back, F or Esc lands.
// Only Delete is a step; the rest is looking and travelling. Inside a
// container only what is inside it can be picked, and a member too small on
// screen to be shown (LOD) is picked as its container.

namespace noodle {

namespace sp = model::space;
using model::Uuid;

namespace {
constexpr double kOrbitPerPx = 0.008;   // radians per pixel dragged
constexpr double kClickSlop = 4;        // px: less than this is a click, not a drag
}

void SpaceView::build_input() {
    m_drag_gesture = Gtk::GestureDrag::create();
    m_drag_gesture->set_button(0);   // any button; begin decides orbit or pan
    m_drag_gesture->signal_drag_begin().connect(sigc::mem_fun(*this, &SpaceView::on_drag_begin));
    m_drag_gesture->signal_drag_update().connect(sigc::mem_fun(*this, &SpaceView::on_drag_update));
    m_drag_gesture->signal_drag_end().connect(sigc::mem_fun(*this, &SpaceView::on_drag_end));
    add_controller(m_drag_gesture);

    auto click = Gtk::GestureClick::create();
    click->set_button(GDK_BUTTON_PRIMARY);
    click->signal_pressed().connect(sigc::mem_fun(*this, &SpaceView::on_double));
    add_controller(click);

    auto motion = Gtk::EventControllerMotion::create();
    motion->signal_motion().connect(sigc::mem_fun(*this, &SpaceView::on_motion));
    motion->signal_leave().connect([this] {
        m_hint_timer.disconnect();
        if (!m_hover.empty() || !m_hint.empty()) { m_hover.clear(); m_hint.clear(); queue_render(); }
    });
    add_controller(motion);

    auto scroll = Gtk::EventControllerScroll::create();
    scroll->set_flags(Gtk::EventControllerScroll::Flags::VERTICAL);
    scroll->signal_scroll().connect(sigc::mem_fun(*this, &SpaceView::on_scroll), false);
    add_controller(scroll);

    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect(sigc::mem_fun(*this, &SpaceView::on_key), false);
    keys->signal_key_released().connect(sigc::mem_fun(*this, &SpaceView::on_key_up));
    add_controller(keys);

    // s009: a fly key held while the view loses the keyboard must not stick.
    auto focus = Gtk::EventControllerFocus::create();
    focus->signal_leave().connect([this] { m_held.clear(); });
    add_controller(focus);
}

void SpaceView::on_drag_begin(double x, double y) {
    grab_focus();
    m_hint.clear();
    m_hint_timer.disconnect();
    const guint button = m_drag_gesture->get_current_button();
    m_drag = button == GDK_BUTTON_PRIMARY ? Drag::Orbit : Drag::Pan;
    m_moved = false;
    m_x0 = x;
    m_y0 = y;
    m_lx = m_ly = 0;
    const auto st = m_drag_gesture->get_current_event_state();
    m_press_toggle = (st & (Gdk::ModifierType::CONTROL_MASK | Gdk::ModifierType::SHIFT_MASK)) != Gdk::ModifierType{};
    if (m_drag == Drag::Pan) set_cursor("grabbing");
}

void SpaceView::on_drag_update(double dx, double dy) {
    if (m_drag == Drag::None) return;
    if (!m_moved && std::hypot(dx, dy) < kClickSlop) return;
    if (!m_moved) set_cursor("grabbing");
    m_moved = true;
    const double ddx = dx - m_lx, ddy = dy - m_ly;
    m_lx = dx;
    m_ly = dy;
    if (m_drag == Drag::Orbit && m_flying) look_around(-ddx * kOrbitPerPx, ddy * kOrbitPerPx);   // s009: grab the view
    else if (m_drag == Drag::Orbit) orbit(-ddx * kOrbitPerPx, ddy * kOrbitPerPx);
    else pan(ddx, ddy);
}

void SpaceView::on_drag_end(double, double) {
    const bool was_click = m_drag == Drag::Orbit && !m_moved;
    m_drag = Drag::None;
    set_cursor(m_hover.empty() ? "default" : "pointer");
    if (!was_click) return;
    // A left click: select what is under it.
    const Uuid hit = pick_at(m_x0, m_y0);
    if (hit.empty()) {
        if (!m_press_toggle) select({});
        return;
    }
    if (m_press_toggle) {
        auto sel = m_sel;
        if (auto it = std::find(sel.begin(), sel.end(), hit); it != sel.end()) sel.erase(it);
        else sel.push_back(hit);
        select(std::move(sel));
    } else {
        select({hit});
    }
}

void SpaceView::on_double(int n, double x, double y) {
    if (n != 2) return;
    const Uuid hit = pick_at(x, y);
    const auto* i = m_map.idea(hit);
    if (!i) fit();
    else if (i->kind == model::Kind::Container) enter(hit);   // M5: in you go
    else refocus(hit);
}

void SpaceView::on_motion(double x, double y) {
    if (m_drag != Drag::None) return;
    const Uuid hit = pick_at(x, y);
    if (hit == m_hover) return;
    m_hover = hit;
    set_cursor(hit.empty() ? "default" : "pointer");
    // M6: the hint card after the pointer rests (R1.5), as on the canvas.
    m_hint.clear();
    m_hint_timer.disconnect();
    if (!hit.empty())
        m_hint_timer = Glib::signal_timeout().connect([this, hit] {
            if (m_hover == hit && m_drag == Drag::None && !m_editor.editing()) { m_hint = hit; queue_render(); }
            return false;
        }, 450);
    queue_render();
}

bool SpaceView::on_scroll(double, double dy) {
    const double f = std::pow(1.12, dy);
    m_hint.clear();
    if (m_flying) {                   // s009: scroll moves you forward / back
        stop_tween();
        cam() = sp::fly(cam(), -dy * sp::fly_speed(scene().radius) * 0.12, 0, 0);
        queue_render();
        return true;
    }
    // M5 (R3.5): inside a container, scrolling well out of it climbs a level.
    if (!m_scope.empty() && dy > 0 && !m_tween && sp::leaves(cam().distance * f, fitted().distance)) {
        leave();
        return true;
    }
    dolly(f);
    return true;
}

bool SpaceView::on_key(guint keyval, guint, Gdk::ModifierType state) {
    const auto mods = state & (Gdk::ModifierType::CONTROL_MASK | Gdk::ModifierType::ALT_MASK |
                               Gdk::ModifierType::SUPER_MASK);
    if (mods != Gdk::ModifierType{}) return false;   // chords belong to the window (Ctrl+Z, Ctrl+1 ...)
    const bool shift = (state & Gdk::ModifierType::SHIFT_MASK) != Gdk::ModifierType{};
    const double step = 0.12;
    if (m_flying) {                   // s009: flying -- these keys steer
        if (fly_key(keyval, true)) return true;
        switch (keyval) {
            case GDK_KEY_Left:  look_around(-0.06, 0); return true;
            case GDK_KEY_Right: look_around(0.06, 0);  return true;
            case GDK_KEY_Up:    look_around(0, 0.06);  return true;
            case GDK_KEY_Down:  look_around(0, -0.06); return true;
            case GDK_KEY_Escape: case GDK_KEY_f: case GDK_KEY_F: set_flying(false); return true;
            default: break;
        }
    }
    switch (keyval) {
        case GDK_KEY_Home:        fit(); return true;
        case GDK_KEY_plus: case GDK_KEY_equal: case GDK_KEY_KP_Add:  zoom_step(1.25); return true;
        case GDK_KEY_minus: case GDK_KEY_KP_Subtract:                zoom_step(1 / 1.25); return true;
        // s009: arrows hop to the nearest idea that way; Shift+arrows orbit.
        case GDK_KEY_Left:  if (shift) orbit(step, 0);  else hop(-1, 0); return true;
        case GDK_KEY_Right: if (shift) orbit(-step, 0); else hop(1, 0);  return true;
        case GDK_KEY_Up:    if (shift) orbit(0, step);  else hop(0, -1); return true;
        case GDK_KEY_Down:  if (shift) orbit(0, -step); else hop(0, 1);  return true;
        case GDK_KEY_a: case GDK_KEY_A: anchor_selected(); return true;
        case GDK_KEY_f: case GDK_KEY_F: set_flying(true); return true;
        case GDK_KEY_j: case GDK_KEY_J: case GDK_KEY_slash: open_jump(); return true;
        case GDK_KEY_Return: case GDK_KEY_KP_Enter: focus_selected(); return true;
        case GDK_KEY_s: case GDK_KEY_S: set_mode(Mode::Sphere); return true;
        case GDK_KEY_r: case GDK_KEY_R: set_mode(Mode::Rings); return true;
        case GDK_KEY_Escape:
            if (!m_sel.empty()) select({});
            else if (!m_scope.empty()) leave();
            else return false;
            return true;
        case GDK_KEY_BackSpace:
            if (m_scope.empty()) return false;
            leave();
            return true;
        case GDK_KEY_Tab: case GDK_KEY_KP_Tab: add_linked(); return true;   // M6
        case GDK_KEY_n: case GDK_KEY_N:  add_free(); return true;
        case GDK_KEY_F2:                 edit_selection(); return true;
        case GDK_KEY_Delete: case GDK_KEY_KP_Delete:
            if (m_sel.empty()) return false;
            delete_selection();
            return true;
        default: return false;
    }
}

// Screen -> a ray from the eye through that pixel -> model::space::pick.
Uuid SpaceView::pick_at(double x, double y) {
    if (get_width() <= 0 || get_height() <= 0) return {};
    const auto& s = scene();
    if (s.blocks.empty()) return {};
    const glm::mat4 inv = glm::inverse(view_proj());
    const float nx = float(2 * x / get_width() - 1), ny = float(1 - 2 * y / get_height());
    glm::vec4 far = inv * glm::vec4(nx, ny, 1, 1);
    far /= far.w;
    const auto& c = cam();
    const auto eye = sp::eye(c);
    glm::vec3 d = glm::vec3(far) - glm::vec3(float(eye.x), float(eye.y), float(eye.z));
    d = glm::normalize(d);
    // M5: inside a scope only its members; members of a container too small
    // on screen fall through to the container; never the scope itself.
    update_lod();
    return sp::pick(s, eye, {d.x, d.y, d.z}, sp::basis(c), [this](const Uuid& id) { return pickable(id); });
}

bool SpaceView::pickable(const Uuid& id) const {
    return id != m_scope && sp::inside(m_map, id, m_scope) && visibility(id) >= 0.5;
}

// ── s009: hop, jump, fly keys ───────────────────────────────────────────────

// What hop() chooses from: every pickable idea in front of the eye, on screen
// or a little past its edge, in px (y down).
std::vector<sp::OnScreen> SpaceView::on_screen() {
    std::vector<sp::OnScreen> out;
    if (get_width() <= 0 || get_height() <= 0) return out;
    const auto& s = scene();
    update_lod();
    const glm::mat4 vp = view_proj();
    for (const auto& [id, b] : s.blocks) {
        if (!pickable(id)) continue;
        const auto p = painted(id);
        const glm::vec4 c = vp * glm::vec4(float(p.x), float(p.y), float(p.z), 1.0f);
        if (c.w <= 1e-4f) continue;
        const double nx = c.x / c.w, ny = c.y / c.w;
        if (std::fabs(nx) > 1.6 || std::fabs(ny) > 1.6) continue;
        out.push_back({id, (nx + 1) / 2 * get_width(), (1 - ny) / 2 * get_height()});
    }
    return out;
}

void SpaceView::hop(double dx, double dy) {
    const auto pts = on_screen();
    if (pts.empty()) return;
    const Uuid from = !m_sel.empty() ? m_sel.front() : m_anchor;
    auto me = std::find_if(pts.begin(), pts.end(), [&from](const sp::OnScreen& o) { return o.id == from; });
    const Uuid to = me == pts.end() ? sp::nearest(pts, get_width() / 2.0, get_height() / 2.0)
                                    : sp::hop(pts, me->x, me->y, dx, dy, from);
    if (to.empty()) { error_bell(); return; }
    anchor_on(to);
}

void SpaceView::open_jump() {
    if (m_flying) set_flying(false);
    m_hint.clear();
    m_hint_timer.disconnect();
    m_jump.open(get_width());
    if (auto lg = log::get(log::Area::Space)) lg->info("jump: open");
}

// Into the container it lives in (the nearest one shown), then anchor on it.
void SpaceView::jump_to(const Uuid& id) {
    const auto* i = m_map.idea(id);
    if (!i) return;
    const auto& s = scene();
    if (!s.blocks.contains(id)) return;
    Uuid want = i->container;
    while (!want.empty() && !s.blocks.contains(want)) want = m_map.idea(want) ? m_map.idea(want)->container : Uuid{};
    if (want != m_scope) set_scope(want, 700);
    anchor_on(id);
    grab_focus();
}

bool SpaceView::fly_key(guint keyval, bool down) {
    guint k = gdk_keyval_to_lower(keyval);
    if (k == GDK_KEY_Shift_R) k = GDK_KEY_Shift_L;
    switch (k) {
        case GDK_KEY_w: case GDK_KEY_a: case GDK_KEY_s: case GDK_KEY_d: case GDK_KEY_q: case GDK_KEY_e:
        case GDK_KEY_Shift_L:
            break;
        default:
            return false;
    }
    if (down) {
        if (m_held.empty()) m_fly_t = g_get_monotonic_time();
        m_held.insert(k);
        ensure_tick();
    } else {
        m_held.erase(k);
    }
    return true;
}

void SpaceView::on_key_up(guint keyval, guint, Gdk::ModifierType) {
    if (m_flying) fly_key(keyval, false);
}

}  // namespace noodle
