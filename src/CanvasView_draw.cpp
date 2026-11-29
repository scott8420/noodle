#include "CanvasView.hpp"

#include <glibmm/markup.h>

#include <algorithm>
#include <cmath>

// CanvasView_draw.cpp -- painting, on dark (R6.1: no utility look; the canvas
// is the show). Order, bottom -> top: background, container frames (outermost
// first), threads, blocks, the drag's extras (band, link line), the hint card.
// World -> screen is one cr transform; the hint card and the band are drawn in
// screen space after it is undone.

namespace noodle {

namespace cv = model::canvas;
using model::Uuid;

namespace {

struct Rgb { double r, g, b; };

constexpr Rgb kBg     {0.075, 0.082, 0.102};
constexpr Rgb kText   {0.94, 0.94, 0.95};
constexpr Rgb kAccent {0.42, 0.68, 1.00};

Rgb kind_colour(const model::Idea& i) {
    if (i.colour) return {i.colour->r / 255.0, i.colour->g / 255.0, i.colour->b / 255.0};
    switch (i.kind) {
        case model::Kind::Core:          return {0.91, 0.66, 0.29};   // amber
        case model::Kind::Part:          return {0.29, 0.72, 0.67};   // teal
        case model::Kind::Embellishment: return {0.62, 0.53, 0.86};   // violet
        case model::Kind::Container:     return {0.40, 0.52, 0.76};   // slate blue
    }
    return {0.6, 0.6, 0.6};
}
Rgb mix(Rgb a, Rgb b, double t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
void set(const Cairo::RefPtr<Cairo::Context>& cr, Rgb c, double a = 1) { cr->set_source_rgba(c.r, c.g, c.b, a); }

void rounded(const Cairo::RefPtr<Cairo::Context>& cr, const cv::Rect& b, double r) {
    r = std::min({r, b.w / 2, b.h / 2});
    cr->begin_new_sub_path();
    cr->arc(b.x + b.w - r, b.y + r, r, -M_PI / 2, 0);
    cr->arc(b.x + b.w - r, b.y + b.h - r, r, 0, M_PI / 2);
    cr->arc(b.x + r, b.y + b.h - r, r, M_PI / 2, M_PI);
    cr->arc(b.x + r, b.y + r, r, M_PI, 3 * M_PI / 2);
    cr->close_path();
}

// A cloud: bumps (arcs) walked round an ellipse inside the box.
void cloud(const Cairo::RefPtr<Cairo::Context>& cr, const cv::Rect& b) {
    const double cx = b.cx(), cy = b.cy(), rx = b.w / 2 * 0.86, ry = b.h / 2 * 0.80;
    const int n = std::clamp(static_cast<int>((b.w + b.h) / 34), 7, 22);
    cr->begin_new_sub_path();
    for (int k = 0; k <= n; ++k) {
        const double a0 = 2 * M_PI * k / n, a1 = 2 * M_PI * (k + 1) / n;
        const double x0 = cx + rx * std::cos(a0), y0 = cy + ry * std::sin(a0);
        const double x1 = cx + rx * std::cos(a1), y1 = cy + ry * std::sin(a1);
        const double am = (a0 + a1) / 2, bump = 1.28;
        const double mx = cx + rx * bump * std::cos(am), my = cy + ry * bump * std::sin(am);
        if (k == 0) cr->move_to(x0, y0);
        if (k < n) cr->curve_to(x0 + (mx - x0) * 0.9, y0 + (my - y0) * 0.9, x1 + (mx - x1) * 0.9, y1 + (my - y1) * 0.9, x1, y1);
    }
    cr->close_path();
}

void shape_path(const Cairo::RefPtr<Cairo::Context>& cr, model::Shape s, const cv::Rect& b) {
    switch (s) {
        case model::Shape::Rect:   rounded(cr, b, 3); break;
        case model::Shape::Cloud:  cloud(cr, b); break;
        case model::Shape::Globe:
            cr->begin_new_sub_path();
            cr->save();
            cr->translate(b.cx(), b.cy());
            cr->scale(b.w / 2, b.h / 2);
            cr->arc(0, 0, 1, 0, 2 * M_PI);
            cr->restore();
            cr->close_path();
            break;
        case model::Shape::Sphere: rounded(cr, b, std::min(b.w, b.h) * 0.42); break;
        case model::Shape::Box:    rounded(cr, b, 14); break;
        default:                   rounded(cr, b, 12); break;   // Rounded
    }
}

}  // namespace

void CanvasView::on_draw(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) {
    prune_selection();
    draw_background(cr, w, h);
    const auto& s = painted();
    if (s.at.empty()) { draw_empty(cr, w, h); return; }
    m_paint = &s;

    cr->save();
    const auto& t = m_map.view(model::views::kCanvas).camera.target;
    cr->translate(w / 2.0, h / 2.0);
    cr->scale(zoom(), zoom());
    cr->translate(-t.x, -t.y);

    for (const auto& f : s.frames) if (const auto* c = m_map.idea(f)) draw_frame(cr, *c);
    for (const auto* th : m_map.threads()) draw_thread(cr, *th);
    for (const auto& b : s.blocks) if (const auto* i = m_map.idea(b)) draw_block(cr, *i);

    // Shift-drag: the thread being drawn, from its idea to the pointer.
    if (m_drag == Drag::Link && s.at.contains(m_press_on)) {
        const auto& a = s.at.at(m_press_on);
        double wx, wy;
        to_world(m_px, m_py, wx, wy);
        set(cr, kAccent, 0.85);
        cr->set_line_width(2.0 / zoom());
        const std::vector<double> dash{6.0 / zoom(), 4.0 / zoom()};
        cr->set_dash(dash, 0);
        cr->move_to(a.x, a.y);
        cr->line_to(wx, wy);
        cr->stroke();
        cr->unset_dash();
    }
    cr->restore();

    if (m_drag == Drag::Band) {
        const double x = std::min(m_x0, m_px), y = std::min(m_y0, m_py);
        const double bw = std::abs(m_px - m_x0), bh = std::abs(m_py - m_y0);
        set(cr, kAccent, 0.10);
        cr->rectangle(x, y, bw, bh);
        cr->fill_preserve();
        set(cr, kAccent, 0.6);
        cr->set_line_width(1);
        cr->stroke();
    }
    draw_hint(cr, w, h);
    m_paint = nullptr;
}

void CanvasView::draw_background(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) {
    set(cr, kBg);
    cr->paint();
    // A faint vignette lifts the middle -- depth without a texture.
    auto g = Cairo::RadialGradient::create(w / 2.0, h / 2.0, 0, w / 2.0, h / 2.0, std::hypot(w, h) / 2);
    g->add_color_stop_rgba(0, 1, 1, 1, 0.035);
    g->add_color_stop_rgba(1, 0, 0, 0, 0.0);
    cr->set_source(g);
    cr->paint();
    // Dot grid every 40 world units, while it is far enough apart to read.
    const double step = 40 * zoom();
    if (step < 14) return;
    double ox, oy;
    to_screen(0, 0, ox, oy);
    ox = std::fmod(ox, step); if (ox < 0) ox += step;
    oy = std::fmod(oy, step); if (oy < 0) oy += step;
    cr->set_source_rgba(1, 1, 1, 0.045);
    for (double y = oy; y < h; y += step)
        for (double x = ox; x < w; x += step) cr->rectangle(x - 0.75, y - 0.75, 1.5, 1.5);
    cr->fill();
}

void CanvasView::draw_empty(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) {
    auto lay = create_pango_layout("");
    lay->set_markup("<span size='large'>An empty map</span>\n"
                    "<span size='small'>Double-click anywhere to add an idea</span>");
    lay->set_alignment(Pango::Alignment::CENTER);
    int lw, lh;
    lay->get_pixel_size(lw, lh);
    set(cr, kText, 0.45);
    cr->move_to((w - lw) / 2.0, (h - lh) / 2.0);
    lay->show_in_cairo_context(cr);
}

// R3.2: a container is translucent, its words a banner inside, out of the way.
void CanvasView::draw_frame(const Cairo::RefPtr<Cairo::Context>& cr, const model::Idea& c) {
    const auto& s = m_paint ? *m_paint : *m_scene;
    const auto it = s.box.find(c.id);
    if (it == s.box.end()) return;
    const cv::Rect& b = it->second;
    const Rgb col = kind_colour(c);
    const bool sel = std::find(m_sel.begin(), m_sel.end(), c.id) != m_sel.end();
    const bool drop = m_drag == Drag::Move && m_drop == c.id;
    const bool hov = m_hover == c.id;

    shape_path(cr, c.shape, b);
    auto g = Cairo::LinearGradient::create(0, b.y, 0, b.y + b.h);
    g->add_color_stop_rgba(0, col.r, col.g, col.b, drop ? 0.24 : 0.14);
    g->add_color_stop_rgba(1, col.r, col.g, col.b, drop ? 0.14 : 0.06);
    cr->set_source(g);
    cr->fill_preserve();
    set(cr, sel || drop ? kAccent : col, sel || drop ? 0.9 : (hov ? 0.6 : 0.38));
    cr->set_line_width((sel || drop ? 2.0 : 1.2) / zoom());
    cr->stroke();

    // The banner: the container's title, top-left inside the frame.
    auto lay = create_pango_layout(c.title.empty() ? Glib::ustring("Untitled") : Glib::ustring(c.title));
    lay->set_font_description(Pango::FontDescription("Sans Bold 11"));
    lay->set_width(static_cast<int>(std::max(20.0, b.w - 28) * PANGO_SCALE));
    lay->set_ellipsize(Pango::EllipsizeMode::END);
    const double inset = c.shape == model::Shape::Sphere ? std::min(b.w, b.h) * 0.16 : 14;
    set(cr, mix(col, kText, 0.55), 0.85);
    cr->move_to(b.x + inset, b.y + 8);
    lay->show_in_cairo_context(cr);
}

// R2.5: faint at rest, brighter on hover, brightest when it or an end is
// selected; with a selection, the threads it doesn't touch dim.
void CanvasView::draw_thread(const Cairo::RefPtr<Cairo::Context>& cr, const model::Thread& t) {
    const auto& s = m_paint ? *m_paint : *m_scene;
    if (!s.box.contains(t.a) || !s.box.contains(t.b)) return;   // an end is filtered out
    const auto* ia = m_map.idea(t.a);
    const auto* ib = m_map.idea(t.b);
    if (!ia || !ib) return;
    const auto& a = s.at.at(t.a);
    const auto& b = s.at.at(t.b);
    const auto c = cv::bow(a, b);

    const auto selected = [&](const Uuid& id) { return std::find(m_sel.begin(), m_sel.end(), id) != m_sel.end(); };
    const bool lit = m_sel_thread == t.id || selected(t.a) || selected(t.b);
    const bool hov = m_hover_thread == t.id || m_hover == t.a || m_hover == t.b;
    const bool any = has_selection();
    double alpha = lit ? 0.95 : hov ? 0.7 : any ? 0.16 : 0.38;

    const Rgb ca = kind_colour(*ia), cb = kind_colour(*ib);
    auto g = Cairo::LinearGradient::create(a.x, a.y, b.x, b.y);
    const double width = (1.0 + 1.5 * std::log2(1 + t.weight)) / std::sqrt(zoom());

    const auto path = [&] {
        cr->move_to(a.x, a.y);
        cr->curve_to(a.x + (c.x - a.x) * 2 / 3, a.y + (c.y - a.y) * 2 / 3,
                     b.x + (c.x - b.x) * 2 / 3, b.y + (c.y - b.y) * 2 / 3, b.x, b.y);
    };
    if (lit || hov) {   // the glow: a wide, faint pass under the line
        g->add_color_stop_rgba(0, ca.r, ca.g, ca.b, alpha * 0.22);
        g->add_color_stop_rgba(1, cb.r, cb.g, cb.b, alpha * 0.22);
        cr->set_source(g);
        cr->set_line_width(width * 5);
        cr->set_line_cap(Cairo::Context::LineCap::ROUND);
        path();
        cr->stroke();
        g = Cairo::LinearGradient::create(a.x, a.y, b.x, b.y);
    }
    g->add_color_stop_rgba(0, ca.r, ca.g, ca.b, alpha);
    g->add_color_stop_rgba(1, cb.r, cb.g, cb.b, alpha);
    cr->set_source(g);
    cr->set_line_width(m_sel_thread == t.id ? width * 1.6 : width);
    path();
    cr->stroke();
}

void CanvasView::draw_block(const Cairo::RefPtr<Cairo::Context>& cr, const model::Idea& i) {
    const auto& s = m_paint ? *m_paint : *m_scene;
    const auto it = s.box.find(i.id);
    if (it == s.box.end()) return;
    const cv::Rect& b = it->second;
    const Rgb col = kind_colour(i);
    const bool sel = std::find(m_sel.begin(), m_sel.end(), i.id) != m_sel.end();
    const bool hov = m_hover == i.id;
    const bool dim = has_selection() && !sel && !hov;

    if (sel) {   // a soft halo
        shape_path(cr, i.shape, {b.x - 5, b.y - 5, b.w + 10, b.h + 10});
        set(cr, kAccent, 0.22);
        cr->fill();
    }
    shape_path(cr, i.shape, b);
    if (i.shape == model::Shape::Globe) {
        // A globe reads as round: light from the top-left.
        auto g = Cairo::RadialGradient::create(b.x + b.w * 0.35, b.y + b.h * 0.3, b.w * 0.05,
                                               b.cx(), b.cy(), b.w * 0.6);
        const Rgb hi = mix(col, kText, 0.25), lo = mix(col, kBg, 0.7);
        g->add_color_stop_rgba(0, hi.r, hi.g, hi.b, 0.95);
        g->add_color_stop_rgba(1, lo.r, lo.g, lo.b, 0.95);
        cr->set_source(g);
    } else {
        auto g = Cairo::LinearGradient::create(0, b.y, 0, b.y + b.h);
        const Rgb top = mix(col, kBg, 0.48), bot = mix(col, kBg, 0.62);
        g->add_color_stop_rgba(0, top.r, top.g, top.b, 0.96);
        g->add_color_stop_rgba(1, bot.r, bot.g, bot.b, 0.96);
        cr->set_source(g);
    }
    cr->fill_preserve();
    set(cr, sel ? kAccent : mix(col, kText, hov ? 0.35 : 0.0), sel ? 1.0 : (hov ? 0.95 : 0.75));
    cr->set_line_width((sel ? 2.2 : 1.3) / std::sqrt(zoom()));
    cr->stroke();

    auto lay = title_layout(i);
    int lw, lh;
    lay->get_pixel_size(lw, lh);
    set(cr, kText, dim ? 0.7 : 1.0);
    // The layout is a centred column lay->get_width() wide (wider than the
    // text): centre the COLUMN on the block, not the text.
    cr->move_to(b.cx() - lay->get_width() / PANGO_SCALE / 2.0, b.cy() - lh / 2.0);
    lay->show_in_cairo_context(cr);
}

// R1.5: the hint card -- more about the idea under the pointer: kind, notes,
// its threads, its container. Screen space, beside the block, kept on screen.
void CanvasView::draw_hint(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) {
    if (m_hint.empty() || m_drag != Drag::None || m_editor.get_visible()) return;
    const auto* i = m_map.idea(m_hint);
    if (!i || !m_scene || !m_scene->box.contains(i->id)) return;

    std::string kind = std::string(model::kind_name(i->kind)) + (i->kind_auto ? " (guessed)" : "");
    Glib::ustring body = "<b>" + Glib::Markup::escape_text(i->title.empty() ? "Untitled" : i->title) + "</b>\n" +
                         "<span size='small' alpha='70%'>" + Glib::Markup::escape_text(kind);
    if (const auto* c = m_map.idea(i->container))
        body += " · in “" + Glib::Markup::escape_text(c->title) + "”";
    if (i->kind == model::Kind::Container)
        body += " · " + std::to_string(m_map.members(i->id).size()) + " inside";
    body += "</span>";
    if (!i->notes.empty()) body += "\n\n" + Glib::Markup::escape_text(i->notes);
    std::string names;
    int n = 0;
    for (const auto& nb : m_map.neighbours(i->id)) {
        const auto* o = m_map.idea(nb);
        if (!o) continue;
        if (n++ == 6) { names += ", …"; break; }
        names += (names.empty() ? "" : ", ") + (o->title.empty() ? std::string("Untitled") : o->title);
    }
    if (!names.empty())
        body += "\n\n<span size='small' alpha='70%'>Threads:</span> " + Glib::Markup::escape_text(names);
    if (i->notes.empty() && names.empty() && i->kind != model::Kind::Container)
        body += "\n\n<span size='small' alpha='55%'>Double-click to edit</span>";

    auto lay = create_pango_layout("");
    lay->set_markup(body);
    lay->set_width(240 * PANGO_SCALE);
    lay->set_wrap(Pango::WrapMode::WORD_CHAR);
    lay->set_height(-14);
    lay->set_ellipsize(Pango::EllipsizeMode::END);
    int lw, lh;
    lay->get_pixel_size(lw, lh);
    const double pad = 12, cw = lw + 2 * pad, ch = lh + 2 * pad;

    const cv::Rect& b = m_scene->box.at(i->id);
    double x1, y0, x0, y1;
    to_screen(b.x + b.w, b.y, x1, y0);
    to_screen(b.x, b.y + b.h, x0, y1);
    double x = x1 + 14, y = y0;
    if (x + cw > w - 8) x = x0 - 14 - cw;   // no room on the right: the left
    x = std::clamp(x, 8.0, std::max(8.0, w - cw - 8));
    y = std::clamp(y, 8.0, std::max(8.0, h - ch - 8));

    const cv::Rect card{x, y, cw, ch};
    rounded(cr, {x + 2, y + 4, cw, ch}, 10);          // shadow
    cr->set_source_rgba(0, 0, 0, 0.35);
    cr->fill();
    rounded(cr, card, 10);
    cr->set_source_rgba(0.14, 0.15, 0.18, 0.97);
    cr->fill_preserve();
    set(cr, kind_colour(*i), 0.55);
    cr->set_line_width(1);
    cr->stroke();
    set(cr, kText);
    cr->move_to(x + pad, y + pad);
    lay->show_in_cairo_context(cr);
}

}  // namespace noodle
