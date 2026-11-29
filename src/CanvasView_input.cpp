#include "CanvasView.hpp"
#include "Log.hpp"
#include "model/Verbs.hpp"

#include <gtkmm/box.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/eventcontrollermotion.h>
#include <gtkmm/eventcontrollerscroll.h>
#include <gtkmm/gestureclick.h>
#include <gtkmm/gesturedrag.h>
#include <gtkmm/gesturezoom.h>
#include <gtkmm/label.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/stringlist.h>
#include <glibmm/main.h>

#include <algorithm>
#include <cmath>

// CanvasView_input.cpp -- gestures and keys -> model::verbs, and the edit
// popover. The canvas's gestures (also in the Hints drawer and the shortcuts
// window):
//
//   double-click empty      a new idea there (inside a container if on one)
//   double-click an idea    edit it (title, kind, notes)
//   drag an idea            move it (and everything selected); drop it on a
//                           container to put it inside, outside to take it out
//   Shift+drag idea->idea   a thread between them
//   drag on empty           rubber-band select (Shift / Ctrl: add to it)
//   click a thread          select it  (+ / - weight, Delete)
//   right / middle drag     pan;  scroll pans, Ctrl+scroll or pinch zooms
//   Tab   new idea off the selection     N  new free idea      L  link two
//   Enter / F2  edit     Delete  delete     arrows  nudge     Home  fit
//   Esc   cancel a drag, else back to Select, else clear the selection
//
// s005 -- the tools (the toolbar, or a key; see CanvasView.hpp):
//   V Select   B Band   H Pan   T Thread   1..5 place a Core / Part /
//   Embellishment / Cloud / Container (one click, then back to Select)

namespace noodle {

namespace cv = model::canvas;
using model::Uuid;
static const model::ViewId& kView = model::views::kCanvas;

void CanvasView::build_input() {
    auto click = Gtk::GestureClick::create();
    click->set_button(GDK_BUTTON_PRIMARY);
    click->signal_pressed().connect(sigc::mem_fun(*this, &CanvasView::on_press));
    add_controller(click);

    m_drag_gesture = Gtk::GestureDrag::create();
    m_drag_gesture->set_button(GDK_BUTTON_PRIMARY);
    m_drag_gesture->signal_drag_begin().connect(sigc::mem_fun(*this, &CanvasView::on_drag_begin));
    m_drag_gesture->signal_drag_update().connect(sigc::mem_fun(*this, &CanvasView::on_drag_update));
    m_drag_gesture->signal_drag_end().connect(sigc::mem_fun(*this, &CanvasView::on_drag_end));
    add_controller(m_drag_gesture);

    for (guint button : {GDK_BUTTON_MIDDLE, GDK_BUTTON_SECONDARY}) {
        auto pan = Gtk::GestureDrag::create();
        pan->set_button(button);
        pan->signal_drag_begin().connect(sigc::mem_fun(*this, &CanvasView::on_pan_begin));
        pan->signal_drag_update().connect(sigc::mem_fun(*this, &CanvasView::on_pan_update));
        add_controller(pan);
    }

    auto motion = Gtk::EventControllerMotion::create();
    motion->signal_motion().connect(sigc::mem_fun(*this, &CanvasView::on_motion));
    motion->signal_leave().connect(sigc::mem_fun(*this, &CanvasView::on_leave));
    add_controller(motion);

    m_scroll_ctl = Gtk::EventControllerScroll::create();
    m_scroll_ctl->set_flags(Gtk::EventControllerScroll::Flags::BOTH_AXES);
    m_scroll_ctl->signal_scroll().connect(sigc::mem_fun(*this, &CanvasView::on_scroll), false);
    add_controller(m_scroll_ctl);

    auto pinch = Gtk::GestureZoom::create();
    pinch->signal_begin().connect([this](Gdk::EventSequence*) { m_pinch = 1; });
    pinch->signal_scale_changed().connect([this, p = pinch.get()](double scale) {
        double cx = get_width() / 2.0, cy = get_height() / 2.0;
        p->get_bounding_box_center(cx, cy);
        if (m_pinch > 0) zoom_at(scale / m_pinch, cx, cy);
        m_pinch = scale;
    });
    add_controller(pinch);

    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect(sigc::mem_fun(*this, &CanvasView::on_key), false);
    add_controller(keys);
}

// ── the edit popover ────────────────────────────────────────────────────────

void CanvasView::build_editor() {
    m_editor.set_name("canvas.editor");
    m_editor.set_parent(*this);
    m_editor.set_autohide(true);
    m_editor.set_position(Gtk::PositionType::BOTTOM);

    auto box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 6);
    box->set_margin(6);
    m_ed_title.set_name("canvas.editor.title");
    m_ed_title.set_width_chars(28);
    m_ed_title.set_placeholder_text("Title");
    m_ed_title.signal_activate().connect([this] { m_editor.popdown(); });
    box->append(m_ed_title);

    auto row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    auto kl = Gtk::make_managed<Gtk::Label>("Kind");
    kl->add_css_class("dim-label");
    std::vector<Glib::ustring> kinds;
    for (auto k : model::kAllKinds) kinds.emplace_back(std::string(model::kind_name(k)));
    m_ed_kind.set_name("canvas.editor.kind");
    m_ed_kind.set_model(Gtk::StringList::create(kinds));
    m_ed_kind.set_hexpand(true);
    m_ed_kind.property_selected().signal_changed().connect([this] {
        if (m_ed_filling || m_ed_id.empty()) return;
        const auto n = m_ed_kind.get_selected();
        if (n >= model::kAllKinds.size()) return;
        // Refused (a container that still has members): put the dropdown back.
        if (!model::verbs::set_kind(m_journal, m_map, m_ed_id, model::kAllKinds[n])) {
            m_ed_filling = true;
            if (const auto* i = m_map.idea(m_ed_id))
                for (std::size_t k = 0; k < model::kAllKinds.size(); ++k)
                    if (model::kAllKinds[k] == i->kind) m_ed_kind.set_selected(static_cast<guint>(k));
            m_ed_filling = false;
        }
    });
    row->append(*kl);
    row->append(m_ed_kind);
    box->append(*row);

    auto scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
    scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    scroll->set_min_content_height(90);
    scroll->set_max_content_height(220);
    scroll->set_propagate_natural_height(true);
    m_ed_notes.set_name("canvas.editor.notes");
    m_ed_notes.set_wrap_mode(Gtk::WrapMode::WORD_CHAR);
    m_ed_notes.set_left_margin(6);
    m_ed_notes.set_right_margin(6);
    m_ed_notes.set_top_margin(4);
    m_ed_notes.set_bottom_margin(4);
    scroll->set_child(m_ed_notes);
    box->append(*scroll);

    auto tip = Gtk::make_managed<Gtk::Label>("Notes show in the hint card.  Enter or click away to finish.");
    tip->add_css_class("dim-label");
    tip->set_xalign(0);
    tip->set_wrap(true);
    tip->set_max_width_chars(36);
    box->append(*tip);
    m_editor.set_child(*box);
    m_editor.signal_closed().connect(sigc::mem_fun(*this, &CanvasView::close_editor));
}

void CanvasView::open_editor(const Uuid& id) {
    const auto* i = m_map.idea(id);
    if (!i) return;
    if (!m_ed_id.empty() && m_ed_id != id) close_editor();
    m_hint.clear();
    m_hint_timer.disconnect();
    m_ed_id = id;
    m_ed_filling = true;
    m_ed_title.set_text(i->title);
    m_ed_notes.get_buffer()->set_text(i->notes);
    for (std::size_t k = 0; k < model::kAllKinds.size(); ++k)
        if (model::kAllKinds[k] == i->kind) m_ed_kind.set_selected(static_cast<guint>(k));
    m_ed_filling = false;

    const auto& s = scene();
    if (auto it = s.box.find(id); it != s.box.end()) {
        double x0, y0, x1, y1;
        to_screen(it->second.x, it->second.y, x0, y0);
        to_screen(it->second.x + it->second.w, it->second.y + it->second.h, x1, y1);
        // A container's frame is big: point at its banner.
        if (i->kind == model::Kind::Container) y1 = std::min(y1, y0 + cv::kBanner * zoom());
        Gdk::Rectangle r(static_cast<int>(x0), static_cast<int>(y0),
                         std::max(1, static_cast<int>(x1 - x0)), std::max(1, static_cast<int>(y1 - y0)));
        m_editor.set_pointing_to(r);
    }
    m_editor.popup();
    m_ed_title.grab_focus();
    m_ed_title.select_region(0, -1);
    queue_draw();
}

void CanvasView::close_editor() {   // the popover closed: what was typed becomes steps
    const Uuid id = m_ed_id;
    m_ed_id.clear();
    if (id.empty()) return;
    if (const auto* i = m_map.idea(id)) {
        const std::string title = m_ed_title.get_text();
        if (title != i->title) model::verbs::set_title(m_journal, m_map, id, title);
    }
    if (const auto* i = m_map.idea(id)) {
        const std::string notes = m_ed_notes.get_buffer()->get_text();
        if (notes != i->notes) model::verbs::set_notes(m_journal, m_map, id, notes);
    }
    grab_focus();
    queue_draw();
}

// ── left button: click, double-click, drag ──────────────────────────────────

void CanvasView::on_press(int n, double x, double y) {
    grab_focus();
    if (n != 2) return;
    if (m_tool == Tool::Pan || m_tool == Tool::Place) return;   // their click is their own
    double wx, wy;
    to_world(x, y, wx, wy);
    const auto& s = scene();
    const Uuid hit = cv::hit(s, m_map, wx, wy);
    const auto* i = hit.empty() ? nullptr : m_map.idea(hit);
    if (!i) { add_at(wx, wy, {}); return; }
    if (i->kind != model::Kind::Container) { select({hit}); open_editor(hit); return; }
    // A container: its banner edits it; its open floor makes a new idea inside.
    if (wy < s.box.at(hit).y + cv::kBanner + 6) { select({hit}); open_editor(hit); }
    else add_at(wx, wy, hit);
}

void CanvasView::on_drag_begin(double x, double y) {
    m_x0 = m_px = x;
    m_y0 = m_py = y;
    m_hint.clear();
    m_hint_timer.disconnect();
    const auto st = m_drag_gesture->get_current_event_state();
    const bool shift = (st & Gdk::ModifierType::SHIFT_MASK) == Gdk::ModifierType::SHIFT_MASK;
    const bool ctrl  = (st & Gdk::ModifierType::CONTROL_MASK) == Gdk::ModifierType::CONTROL_MASK;
    m_press_toggle = shift || ctrl;
    m_link_ok = (shift || m_tool == Tool::Link) && !ctrl;

    if (m_tool == Tool::Pan) {   // the hand: left drag is the camera
        on_pan_begin(x, y);
        m_drag = Drag::Pan;
        update_cursor();
        return;
    }

    double wx, wy;
    to_world(x, y, wx, wy);
    const auto& s = scene();
    m_press_on = cv::hit(s, m_map, wx, wy);
    m_drag = Drag::Pending;
    if (m_tool == Tool::Place) {
        // Empty canvas, or a container's open floor: the click places there.
        // On an idea (or a banner) it is an ordinary press.
        const auto* on = m_press_on.empty() ? nullptr : m_map.idea(m_press_on);
        if (!on) { m_place_in.clear(); m_drag = Drag::Place; return; }
        if (on->kind == model::Kind::Container && wy >= s.box.at(m_press_on).y + cv::kBanner + 6) {
            m_place_in = m_press_on;
            m_drag = Drag::Place;
            return;
        }
    }
    if (m_tool == Tool::Band) {   // the band starts wherever the press is
        if (!m_press_toggle) select({});
        return;
    }
    if (m_press_on.empty()) {
        const auto th = hit_thread(wx, wy);
        if (!th.empty()) { select_thread(th); m_drag = Drag::None; return; }
        if (!m_press_toggle) select({});
        return;
    }
    if (ctrl) {   // Ctrl+click toggles, and never drags
        auto sel = m_sel;
        if (auto it = std::find(sel.begin(), sel.end(), m_press_on); it != sel.end()) sel.erase(it);
        else sel.push_back(m_press_on);
        select(sel);
        m_drag = Drag::None;
        return;
    }
    if (!shift && std::find(m_sel.begin(), m_sel.end(), m_press_on) == m_sel.end()) select({m_press_on});
}

void CanvasView::on_drag_update(double dx, double dy) {
    m_px = m_x0 + dx;
    m_py = m_y0 + dy;
    if (m_drag == Drag::Pending) {
        if (std::hypot(dx, dy) < 4) return;
        if (m_press_on.empty() || m_tool == Tool::Band) {
            m_drag = Drag::Band;
        } else if (m_link_ok) {
            m_drag = Drag::Link;
        } else {
            // Move: the selection, and everything inside any container in it.
            const auto& s = scene();
            std::set<Uuid> set(m_sel.begin(), m_sel.end());
            for (const auto& id : m_sel)
                for (const auto& d : m_map.descendants(id)) set.insert(d);
            m_moving.clear();
            m_start.clear();
            for (const auto& id : set)
                if (auto it = s.at.find(id); it != s.at.end()) { m_moving.push_back(id); m_start[id] = it->second; }
            if (m_moving.empty()) { m_drag = Drag::None; return; }
            m_frozen = s.at;   // nothing else moves while the pointer does
            model::verbs::drag_begin(m_journal, m_map, kView, m_moving);
            m_drag = Drag::Move;
            m_scene.reset();
        }
    }
    switch (m_drag) {
        case Drag::Move: {
            const double z = zoom();
            for (const auto& id : m_moving) {
                const auto& p = m_start.at(id);
                model::verbs::drag_to(m_journal, m_map, kView, id, {p.x + dx / z, p.y + dy / z, 0});
            }
            double wx, wy;
            to_world(m_px, m_py, wx, wy);
            m_drop = cv::drop_target(scene(), m_map, wx, wy, {m_moving.begin(), m_moving.end()});
            break;
        }
        case Drag::Link: {
            double wx, wy;
            to_world(m_px, m_py, wx, wy);
            const Uuid h = cv::hit(scene(), m_map, wx, wy);
            m_hover = h == m_press_on ? Uuid{} : h;
            queue_draw();
            break;
        }
        case Drag::Band: queue_draw(); break;
        case Drag::Pan:  on_pan_update(dx, dy); break;
        default: break;
    }
}

void CanvasView::on_drag_end(double dx, double dy) {
    m_px = m_x0 + dx;
    m_py = m_y0 + dy;
    double wx, wy;
    to_world(m_px, m_py, wx, wy);
    const Drag was = m_drag;
    m_drag = Drag::None;
    switch (was) {
        case Drag::Pan:
            update_cursor();
            break;
        case Drag::Place:
            // A click, not a drag (a drag that wanders off is a change of mind).
            if (std::hypot(dx, dy) < 8) {
                double px, py;
                to_world(m_x0, m_y0, px, py);
                place_at(px, py, m_place_in);
            }
            m_place_in.clear();
            break;
        case Drag::Move: {
            // The drop: the top of what moved (ideas whose container did not
            // move with them) goes into the frame under the pointer, or out to
            // the top level -- INSIDE the gesture, so it is the same step.
            const std::set<Uuid> moving(m_moving.begin(), m_moving.end());
            std::vector<Uuid> tops;
            for (const auto& id : m_moving) {
                const auto* i = m_map.idea(id);
                if (i && !moving.contains(i->container) && i->container != m_drop) tops.push_back(id);
            }
            if (!tops.empty()) model::verbs::move_into(m_journal, m_map, tops, m_drop);
            model::verbs::drag_end(m_journal);
            m_journal.reselect(selection_keys());
            m_moving.clear();
            m_start.clear();
            m_frozen.clear();
            m_drop.clear();
            break;
        }
        case Drag::Band: {
            double ax, ay;
            to_world(m_x0, m_y0, ax, ay);
            const cv::Rect r{std::min(ax, wx), std::min(ay, wy), std::abs(wx - ax), std::abs(wy - ay)};
            auto ids = cv::inside(scene(), m_map, r);
            if (m_press_toggle)
                for (const auto& id : m_sel)
                    if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
            select(ids);
            break;
        }
        case Drag::Link: {
            const Uuid to = cv::hit(scene(), m_map, wx, wy);
            m_hover.clear();
            if (!to.empty() && to != m_press_on) {
                const Uuid t = model::verbs::add_thread(m_journal, m_map, m_press_on, to);
                if (!t.empty()) { select_thread(t); m_journal.reselect(selection_keys()); }
            }
            break;
        }
        case Drag::Pending:
            // A click without a drag: on an idea, it becomes the selection
            // (Shift+click toggles it instead).
            if (!m_press_on.empty()) {
                if (m_press_toggle) {
                    auto sel = m_sel;
                    if (auto it = std::find(sel.begin(), sel.end(), m_press_on); it != sel.end()) sel.erase(it);
                    else sel.push_back(m_press_on);
                    select(sel);
                } else {
                    select({m_press_on});
                }
            }
            break;
        default: break;
    }
    m_scene.reset();
    queue_draw();
}

void CanvasView::cancel_drag() {
    if (m_drag == Drag::None) return;
    if (m_drag == Drag::Move) m_journal.cancel();   // every pin back, no step
    m_drag = Drag::None;
    m_place_in.clear();
    m_moving.clear();
    m_start.clear();
    m_frozen.clear();
    m_drop.clear();
    m_hover.clear();
    m_drag_gesture->reset();
    m_scene.reset();
    queue_draw();
}

// ── pan, zoom, hover ────────────────────────────────────────────────────────

void CanvasView::on_pan_begin(double, double) {
    const auto& t = m_map.view(kView).camera.target;
    m_pan_tx = t.x;
    m_pan_ty = t.y;
    m_hint.clear();
}

void CanvasView::on_pan_update(double dx, double dy) {
    auto& cam = m_map.view_mut(kView).camera;
    cam.target.x = m_pan_tx - dx / zoom();
    cam.target.y = m_pan_ty - dy / zoom();
    queue_draw();
}

bool CanvasView::on_scroll(double dx, double dy) {
    m_hint.clear();
    const auto st = m_scroll_ctl->get_current_event_state();
    const bool ctrl = (st & Gdk::ModifierType::CONTROL_MASK) == Gdk::ModifierType::CONTROL_MASK;
    const bool wheel = m_scroll_ctl->get_unit() == Gdk::ScrollUnit::WHEEL;
    if (ctrl) {
        zoom_at(std::pow(1.12, -dy * (wheel ? 1.0 : 0.1)), m_px, m_py);
    } else {
        const double k = wheel ? 48.0 : 1.0;
        pan_by(-dx * k, -dy * k);
    }
    return true;
}

void CanvasView::on_motion(double x, double y) {
    m_px = x;
    m_py = y;
    if (m_drag != Drag::None) return;
    double wx, wy;
    to_world(x, y, wx, wy);
    const auto& s = scene();
    const Uuid h = cv::hit(s, m_map, wx, wy);
    const Uuid ht = h.empty() ? hit_thread(wx, wy) : Uuid{};
    if (h == m_hover && ht == m_hover_thread) return;
    m_hover = h;
    m_hover_thread = ht;
    update_cursor();
    // The hint card follows the pointer after it rests (R1.5).
    m_hint.clear();
    m_hint_timer.disconnect();
    if (!h.empty())
        m_hint_timer = Glib::signal_timeout().connect([this, h] {
            if (m_hover == h && m_drag == Drag::None) { m_hint = h; queue_draw(); }
            return false;
        }, 450);
    queue_draw();
}

void CanvasView::on_leave() {
    m_hover.clear();
    m_hover_thread.clear();
    m_hint.clear();
    m_hint_timer.disconnect();
    queue_draw();
}

// ── keys ────────────────────────────────────────────────────────────────────

void CanvasView::nudge(double dx, double dy) {
    if (m_sel.empty()) return;
    const auto& s = scene();
    std::set<Uuid> set(m_sel.begin(), m_sel.end());
    for (const auto& id : m_sel) for (const auto& d : m_map.descendants(id)) set.insert(d);
    std::map<Uuid, model::Vec3> at;
    for (const auto& id : set) if (auto it = s.at.find(id); it != s.at.end()) at[id] = it->second;
    if (at.empty()) return;
    std::vector<Uuid> ids;
    for (const auto& [id, p] : at) ids.push_back(id);
    model::verbs::drag_begin(m_journal, m_map, kView, ids);
    for (const auto& [id, p] : at) model::verbs::drag_to(m_journal, m_map, kView, id, {p.x + dx, p.y + dy, 0});
    model::verbs::drag_end(m_journal);
    m_journal.reselect(selection_keys());
}

bool CanvasView::on_key(guint keyval, guint, Gdk::ModifierType state) {
    const auto mods = state & (Gdk::ModifierType::CONTROL_MASK | Gdk::ModifierType::SHIFT_MASK |
                               Gdk::ModifierType::ALT_MASK);
    const bool none  = mods == Gdk::ModifierType{};
    const bool shift = mods == Gdk::ModifierType::SHIFT_MASK;
    const bool ctrl  = mods == Gdk::ModifierType::CONTROL_MASK;
    const double step = shift ? 50 : 10;
    switch (keyval) {
        case GDK_KEY_Escape:
            if (!none) return false;
            if (m_drag != Drag::None) { cancel_drag(); return true; }
            if (m_tool != Tool::Select) { set_tool(Tool::Select); return true; }
            if (has_selection()) { select({}); return true; }
            return false;   // the window's Esc (drawers) gets it
        case GDK_KEY_Delete: case GDK_KEY_KP_Delete: case GDK_KEY_BackSpace:
            if (!none) return false;
            delete_selection();
            return true;
        case GDK_KEY_Return: case GDK_KEY_KP_Enter: case GDK_KEY_F2:
            if (!none) return false;
            edit_selection();
            return true;
        case GDK_KEY_Tab:
            if (!none) return false;
            add_linked();
            return true;
        case GDK_KEY_n: case GDK_KEY_Insert:
            if (!none) return false;
            add_free();
            return true;
        case GDK_KEY_l:
            if (!none) return false;
            link_selected();
            return true;
        case GDK_KEY_a:
            if (!ctrl) return false;
            {
                std::vector<Uuid> all;
                for (const auto* i : m_map.ideas()) if (scene().box.contains(i->id)) all.push_back(i->id);
                select(all);
            }
            return true;
        // s005: the tools (the toolbar shows which is on).
        case GDK_KEY_v: if (!none) return false; set_tool(Tool::Select); return true;
        case GDK_KEY_b: if (!none) return false; set_tool(Tool::Band);   return true;
        case GDK_KEY_h: if (!none) return false; set_tool(Tool::Pan);    return true;
        case GDK_KEY_t: if (!none) return false; set_tool(Tool::Link);   return true;
        case GDK_KEY_1: if (!none) return false; set_tool(Tool::Place, {model::Kind::Core, model::Shape::Globe}); return true;
        case GDK_KEY_2: if (!none) return false; set_tool(Tool::Place, {model::Kind::Part, model::Shape::Rounded}); return true;
        case GDK_KEY_3: if (!none) return false; set_tool(Tool::Place, {model::Kind::Embellishment, model::Shape::Rect}); return true;
        case GDK_KEY_4: if (!none) return false; set_tool(Tool::Place, {model::Kind::Part, model::Shape::Cloud}); return true;
        case GDK_KEY_5: if (!none) return false; set_tool(Tool::Place, {model::Kind::Container, model::Shape::Box}); return true;
        case GDK_KEY_Home:
            if (!none) return false;
            fit();
            return true;
        case GDK_KEY_0: case GDK_KEY_KP_0:
            if (!ctrl) return false;
            reset_zoom();
            return true;
        case GDK_KEY_plus: case GDK_KEY_equal: case GDK_KEY_KP_Add:
        case GDK_KEY_minus: case GDK_KEY_KP_Subtract: {
            if (ctrl) return false;
            const bool up = keyval != GDK_KEY_minus && keyval != GDK_KEY_KP_Subtract;
            if (const auto* t = m_sel_thread.empty() ? nullptr : m_map.thread(m_sel_thread))
                model::verbs::set_weight(m_journal, m_map, t->id, up ? t->weight * 1.25 : t->weight / 1.25);
            else
                zoom_at(up ? 1.2 : 1 / 1.2, get_width() / 2.0, get_height() / 2.0);
            return true;
        }
        case GDK_KEY_Left:  if (!none && !shift) return false; nudge(-step, 0); return !m_sel.empty();
        case GDK_KEY_Right: if (!none && !shift) return false; nudge(step, 0);  return !m_sel.empty();
        case GDK_KEY_Up:    if (!none && !shift) return false; nudge(0, -step); return !m_sel.empty();
        case GDK_KEY_Down:  if (!none && !shift) return false; nudge(0, step);  return !m_sel.empty();
        default: return false;
    }
}

}  // namespace noodle
