#include "CanvasView.hpp"
#include "Log.hpp"
#include "model/Verbs.hpp"

#include <algorithm>
#include <cmath>

// CanvasView.cpp -- lifecycle, the camera, the scene, selection, and the verbs
// the Shell's menu and the canvas's keys share. Drawing is CanvasView_draw.cpp;
// gestures and the popover are CanvasView_input.cpp (index: CanvasView.hpp).

namespace noodle {

namespace cv = model::canvas;
using model::Uuid;
static const model::ViewId& kView = model::views::kCanvas;

CanvasView::CanvasView(model::Map& map, model::MapJournal& journal)
    : m_map(map), m_journal(journal) {
    set_name("canvas.view");
    set_hexpand(true);
    set_vexpand(true);
    set_focusable(true);
    set_can_focus(true);
    set_draw_func(sigc::mem_fun(*this, &CanvasView::on_draw));
    build_input();
    build_editor();
}

CanvasView::~CanvasView() {
    if (m_tick) remove_tick_callback(m_tick);
    m_hint_timer.disconnect();
    m_editor.unparent();
}

// ── lifecycle ───────────────────────────────────────────────────────────────

void CanvasView::map_changed() {   // every put: cheap -- drop the cache, redraw at the next frame
    m_scene.reset();
    queue_draw();
}

void CanvasView::map_replaced() {  // New / Open: nothing from the old map survives
    if (m_journal.in_gesture()) m_journal.cancel();
    m_drag = Drag::None;
    m_moving.clear();
    m_start.clear();
    m_drop.clear();
    m_hover.clear();
    m_hover_thread.clear();
    m_hint.clear();
    m_hint_timer.disconnect();
    m_ed_id.clear();
    m_editor.popdown();
    m_sel.clear();
    m_sel_thread.clear();
    m_sizes.clear();
    m_scene.reset();
    m_shown.reset();          // a new map appears where it is: no settle
    m_between.reset();
    m_from.clear();
    m_from_at.clear();
    m_frozen.clear();
    m_sel_changed.emit();
    queue_draw();
}

// ── the scene ───────────────────────────────────────────────────────────────

const cv::Scene& CanvasView::scene() {
    if (!m_scene) {
        static const std::map<Uuid, model::Vec3> none;
        const bool moving = m_drag == Drag::Move;
        m_scene = cv::arrange(m_map, kView, [this](const model::Idea& i) { return measure(i); },
                              moving ? m_start : none, moving ? &m_frozen : nullptr);
        if (!moving) start_settle();
    }
    return *m_scene;
}

// The layout moved something that was on screen: glide every moved box from
// where it was last painted (mid-settle too) to its new place. New ideas just
// appear; gone ones just go.
void CanvasView::start_settle() {
    if (!m_shown) return;
    std::map<Uuid, cv::Rect> from;
    std::map<Uuid, model::Vec3> from_at;
    for (const auto& [id, b] : m_scene->box) {
        const auto old = m_shown->box.find(id);
        if (old == m_shown->box.end()) continue;
        const cv::Rect& o = old->second;
        if (std::fabs(o.x - b.x) + std::fabs(o.y - b.y) + std::fabs(o.w - b.w) + std::fabs(o.h - b.h) < 0.5) continue;
        from[id] = o;
        if (auto a = m_shown->at.find(id); a != m_shown->at.end()) from_at[id] = a->second;
    }
    if (from.empty()) { m_from.clear(); m_from_at.clear(); return; }
    m_from = std::move(from);
    m_from_at = std::move(from_at);
    m_settle_t0 = g_get_monotonic_time();
    if (!m_tick)
        m_tick = add_tick_callback([this](const Glib::RefPtr<Gdk::FrameClock>&) {
            queue_draw();
            if (!m_from.empty()) return true;
            m_tick = 0;
            return false;
        });
}

const cv::Scene& CanvasView::painted() {
    const auto& s = scene();
    if (m_from.empty()) { m_shown = s; return s; }
    const double t = (g_get_monotonic_time() - m_settle_t0) / 1000.0 / m_settle_ms;
    if (t >= 1) {
        m_from.clear();
        m_from_at.clear();
        m_settle_ms = 450;
        m_shown = s;
        return s;
    }
    const double e = 1 - (1 - t) * (1 - t) * (1 - t);   // ease out: quick, then settling
    const auto lerp = [e](double a, double b) { return a + (b - a) * e; };
    m_between = s;
    for (const auto& [id, f] : m_from) {
        auto b = m_between->box.find(id);
        if (b == m_between->box.end()) continue;
        cv::Rect& r = b->second;
        r = {lerp(f.x, r.x), lerp(f.y, r.y), lerp(f.w, r.w), lerp(f.h, r.h)};
        if (auto a = m_from_at.find(id); a != m_from_at.end() && m_between->at.contains(id)) {
            auto& at = m_between->at[id];
            at = {lerp(a->second.x, at.x), lerp(a->second.y, at.y), 0};
        }
    }
    m_shown = *m_between;
    return *m_between;
}

namespace {
const char* font_for(model::Kind k) {
    switch (k) {
        case model::Kind::Core:          return "Sans Bold 12";
        case model::Kind::Embellishment: return "Sans 9.5";
        case model::Kind::Container:     return "Sans Bold 11";
        default:                         return "Sans 10.5";
    }
}
constexpr int kWrap = 168;   // px: a block's text column
}  // namespace

Glib::RefPtr<Pango::Layout> CanvasView::title_layout(const model::Idea& i) {
    auto lay = create_pango_layout(i.title.empty() ? Glib::ustring("Untitled") : Glib::ustring(i.title));
    lay->set_font_description(Pango::FontDescription(font_for(i.kind)));
    lay->set_width(kWrap * PANGO_SCALE);
    lay->set_wrap(Pango::WrapMode::WORD_CHAR);
    lay->set_alignment(Pango::Alignment::CENTER);
    lay->set_height(-4);   // at most four lines, then an ellipsis
    lay->set_ellipsize(Pango::EllipsizeMode::END);
    return lay;
}

cv::Size CanvasView::measure(const model::Idea& i) {
    const std::string key = std::string(model::shape_name(i.shape)) + "|" +
                            std::string(model::kind_name(i.kind)) + "|" + i.title;
    if (auto it = m_sizes.find(key); it != m_sizes.end()) return it->second;
    int w = 0, h = 0;
    auto lay = title_layout(i);
    lay->get_pixel_size(w, h);
    // The layout's logical width is the wrap width when it wraps; use ink.
    Pango::Rectangle ink, logical;
    lay->get_pixel_extents(ink, logical);
    w = std::min(w, std::max(ink.get_width(), 1) + 2);
    cv::Size s;
    switch (i.shape) {
        case model::Shape::Rect:    s = {w + 26.0, h + 16.0}; break;
        case model::Shape::Cloud:   s = {w + 52.0, h + 38.0}; break;
        case model::Shape::Globe: {
            const double d = std::max(w + 30.0, h + 30.0) * 1.04;
            s = {d, d};
            break;
        }
        default:                    s = {w + 32.0, h + 20.0}; break;
    }
    s.w = std::max(s.w, 72.0);
    s.h = std::max(s.h, 34.0);
    m_sizes[key] = s;
    return s;
}

std::string CanvasView::hit_thread(double wx, double wy) const {
    if (!m_scene) return {};
    const double tol = 7.0 / zoom();
    for (const auto* t : m_map.threads()) {
        auto a = m_scene->at.find(t->a), b = m_scene->at.find(t->b);
        if (a == m_scene->at.end() || b == m_scene->at.end()) continue;
        if (!m_scene->box.contains(t->a) || !m_scene->box.contains(t->b)) continue;
        const auto c = cv::bow(a->second, b->second);
        model::Vec3 p = a->second;
        for (int n = 1; n <= 24; ++n) {
            const auto q = cv::on_curve(a->second, c, b->second, n / 24.0);
            // distance from (wx, wy) to segment p-q
            const double vx = q.x - p.x, vy = q.y - p.y;
            const double len2 = vx * vx + vy * vy;
            double u = len2 > 0 ? ((wx - p.x) * vx + (wy - p.y) * vy) / len2 : 0;
            u = std::clamp(u, 0.0, 1.0);
            const double ex = p.x + u * vx - wx, ey = p.y + u * vy - wy;
            if (ex * ex + ey * ey <= tol * tol) return t->id;
            p = q;
        }
    }
    return {};
}

// ── the camera (not a step: R9.1) ───────────────────────────────────────────

double CanvasView::zoom() const {
    const double d = m_map.view(kView).camera.distance;
    return d > 0 ? std::clamp(10.0 / d, 0.15, 4.0) : 1.0;
}

void CanvasView::to_screen(double wx, double wy, double& sx, double& sy) const {
    const auto& t = m_map.view(kView).camera.target;
    sx = (wx - t.x) * zoom() + get_width() / 2.0;
    sy = (wy - t.y) * zoom() + get_height() / 2.0;
}

void CanvasView::to_world(double sx, double sy, double& wx, double& wy) const {
    const auto& t = m_map.view(kView).camera.target;
    wx = (sx - get_width() / 2.0) / zoom() + t.x;
    wy = (sy - get_height() / 2.0) / zoom() + t.y;
}

void CanvasView::pan_by(double dx, double dy) {
    auto& cam = m_map.view_mut(kView).camera;
    cam.target.x -= dx / zoom();
    cam.target.y -= dy / zoom();
    queue_draw();
}

void CanvasView::zoom_at(double factor, double sx, double sy) {
    double wx, wy;
    to_world(sx, sy, wx, wy);
    auto& cam = m_map.view_mut(kView).camera;
    const double z = std::clamp(zoom() * factor, 0.15, 4.0);
    cam.distance = 10.0 / z;
    // keep (wx, wy) under the pointer
    cam.target.x = wx - (sx - get_width() / 2.0) / z;
    cam.target.y = wy - (sy - get_height() / 2.0) / z;
    queue_draw();
}

void CanvasView::fit() {
    const auto& s = scene();
    auto& cam = m_map.view_mut(kView).camera;
    if (s.box.empty()) {
        cam.target = {};
        cam.distance = 10;
        queue_draw();
        return;
    }
    double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
    for (const auto& [id, b] : s.box) {
        x0 = std::min(x0, b.x); y0 = std::min(y0, b.y);
        x1 = std::max(x1, b.x + b.w); y1 = std::max(y1, b.y + b.h);
    }
    const double W = std::max(get_width(), 200), H = std::max(get_height(), 200);
    const double z = std::clamp(std::min(W / (x1 - x0 + 120), H / (y1 - y0 + 120)), 0.15, 1.5);
    cam.target = {(x0 + x1) / 2, (y0 + y1) / 2, 0};
    cam.distance = 10.0 / z;
    queue_draw();
}

void CanvasView::zoom_step(double factor) {
    zoom_at(factor, get_width() / 2.0, get_height() / 2.0);
}

void CanvasView::set_tool(Tool t, Stamp stamp) {
    if (t == m_tool && (t != Tool::Place || stamp == m_stamp)) return;
    if (m_drag != Drag::None) cancel_drag();
    m_tool = t;
    if (t == Tool::Place) m_stamp = stamp;
    update_cursor();
    m_tool_changed.emit();
    queue_draw();
}

void CanvasView::update_cursor() {
    if (m_drag == Drag::Pan) { set_cursor("grabbing"); return; }
    const bool over = !m_hover.empty() || !m_hover_thread.empty();
    switch (m_tool) {
        case Tool::Pan:   set_cursor("grab"); break;
        case Tool::Band:  set_cursor("crosshair"); break;
        case Tool::Place: set_cursor(over && m_hover.empty() ? "default" : "copy"); break;
        case Tool::Link:  set_cursor(m_hover.empty() ? "crosshair" : "alias"); break;
        default:          set_cursor(over ? "pointer" : "default"); break;
    }
}

void CanvasView::reset_zoom() {
    zoom_at(1.0 / zoom(), get_width() / 2.0, get_height() / 2.0);
}

// ── selection (not a step) ──────────────────────────────────────────────────

void CanvasView::select(std::vector<Uuid> ids) {
    m_sel = std::move(ids);
    m_sel_thread.clear();
    m_sel_changed.emit();
    queue_draw();
}

void CanvasView::select_thread(const Uuid& id) {
    m_sel.clear();
    m_sel_thread = id;
    m_sel_changed.emit();
    queue_draw();
}

void CanvasView::prune_selection() {
    const auto before = m_sel.size();
    std::erase_if(m_sel, [this](const Uuid& id) { return !m_map.idea(id); });
    bool changed = before != m_sel.size();
    if (!m_sel_thread.empty() && !m_map.thread(m_sel_thread)) { m_sel_thread.clear(); changed = true; }
    if (changed) m_sel_changed.emit();
}

std::vector<std::string> CanvasView::selection_keys() const {
    std::vector<std::string> k;
    for (const auto& id : m_sel) k.push_back(model::key::idea(id));
    if (!m_sel_thread.empty()) k.push_back(model::key::thread(m_sel_thread));
    return k;
}

void CanvasView::apply_keys(const std::vector<std::string>& keys) {
    std::vector<Uuid> ids;
    Uuid thread;
    for (const auto& k : keys) {
        if (k.rfind("i:", 0) == 0 && m_map.idea(k.substr(2))) ids.push_back(k.substr(2));
        else if (k.rfind("t:", 0) == 0 && m_map.thread(k.substr(2)) && thread.empty()) thread = k.substr(2);
        // a pin key ("p:canvas|<uuid>") means that idea moved: select it
        else if (k.rfind("p:", 0) == 0) {
            const auto bar = k.find('|');
            if (bar != std::string::npos && m_map.idea(k.substr(bar + 1))) ids.push_back(k.substr(bar + 1));
        }
    }
    if (!ids.empty()) select(ids);
    else if (!thread.empty()) select_thread(thread);
    else select({});
}

// ── verbs (each ONE call through the door) ──────────────────────────────────

void CanvasView::add_at(double wx, double wy, const Uuid& container) {
    // Made off a container: inside it, a Part, no thread (model.md #4, #6).
    const Uuid id = model::verbs::add_idea(m_journal, m_map,
        {.title = "New idea", .from = container, .view = kView, .at = model::Vec3{wx, wy, 0}});
    if (id.empty()) return;
    m_scene.reset();
    select({id});
    m_journal.reselect(selection_keys());
    open_editor(id);
}

void CanvasView::place_at(double wx, double wy, const Uuid& container) {
    // The Place tool: one step, like a double-click, but of the stamp's kind
    // and shape (chosen, so never re-guessed). The tool is one-shot.
    const auto st = m_stamp;
    set_tool(Tool::Select);
    const Uuid id = model::verbs::add_idea(m_journal, m_map,
        {.title = "New " + std::string(model::kind_name(st.kind)), .container = container,
         .kind = st.kind, .shape = st.shape, .view = kView, .at = model::Vec3{wx, wy, 0}});
    if (id.empty()) return;
    m_scene.reset();
    select({id});
    m_journal.reselect(selection_keys());
    open_editor(id);
}

void CanvasView::add_free() {
    double wx, wy;
    to_world(get_width() / 2.0, get_height() / 2.0, wx, wy);
    const auto& s = scene();
    const cv::Rect here{wx - 60, wy - 22, 120, 44};
    bool taken = false;
    for (const auto& b : s.blocks) if (s.box.at(b).overlaps(here, 16)) { taken = true; break; }
    if (taken) {
        const auto c = cv::free_spot(s, {wx, wy, 0}, {120, 44});
        wx = c.x;
        wy = c.y;
    }
    add_at(wx, wy, {});
}

void CanvasView::add_linked() {
    if (m_sel.empty()) { add_free(); return; }
    const Uuid from = m_sel.front();
    const auto& s = scene();
    auto it = s.at.find(from);
    model::Vec3 at = it != s.at.end() ? it->second : model::Vec3{};
    if (const auto* f = m_map.idea(from); f && f->kind == model::Kind::Container) {
        // inside the box: next to its last member, or at its spot
        const auto mem = m_map.members(from);
        if (!mem.empty() && s.at.contains(mem.back()->id)) at = s.at.at(mem.back()->id);
    }
    at = cv::free_spot(s, at, {120, 44});
    const Uuid id = model::verbs::add_idea(m_journal, m_map,
        {.title = "New idea", .from = from, .view = kView, .at = at});
    if (id.empty()) return;
    m_scene.reset();
    select({id});
    m_journal.reselect(selection_keys());
    open_editor(id);
}

void CanvasView::link_selected() {
    if (m_sel.size() != 2) return;
    const Uuid t = model::verbs::add_thread(m_journal, m_map, m_sel[0], m_sel[1]);
    if (t.empty()) return;   // already joined, or a self-thread: refused, no step
    select_thread(t);
    m_journal.reselect(selection_keys());
}

void CanvasView::delete_selection() {
    bool done = false;
    if (!m_sel_thread.empty()) done = model::verbs::delete_thread(m_journal, m_map, m_sel_thread);
    else if (!m_sel.empty())   done = model::verbs::delete_ideas(m_journal, m_map, m_sel);
    if (!done) return;
    if (m_ed_id.size() && !m_map.idea(m_ed_id)) { m_ed_id.clear(); m_editor.popdown(); }
    select({});
    m_journal.reselect({});
    if (auto lg = log::get(log::Area::Shell)) lg->info("canvas: delete -> {}", m_journal.undo_label());
}

void CanvasView::tidy() {
    if (!model::verbs::tidy(m_journal, m_map, kView)) return;   // nothing pinned: already tidy
    m_settle_ms = 800;   // Tidy settles slower than an everyday nudge (R6.2)
    m_scene.reset();
    queue_draw();
}

void CanvasView::edit_selection() {
    if (m_sel.size() == 1) open_editor(m_sel.front());
}

}  // namespace noodle
