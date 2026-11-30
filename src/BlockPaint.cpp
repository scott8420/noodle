#include "BlockPaint.hpp"

#include <glibmm/markup.h>

#include <algorithm>
#include <cmath>

// BlockPaint.cpp -- see the header. Moved out of CanvasView_draw.cpp /
// CanvasView.cpp in s006 so the Space view's billboards share the canvas look.

namespace noodle::paint {

namespace cv = model::canvas;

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
void set(const Cairo::RefPtr<Cairo::Context>& cr, Rgb c, double a) { cr->set_source_rgba(c.r, c.g, c.b, a); }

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


const char* font_for(model::Kind k) {
    switch (k) {
        case model::Kind::Core:          return "Sans Bold 12";
        case model::Kind::Embellishment: return "Sans 9.5";
        case model::Kind::Container:     return "Sans Bold 11";
        default:                         return "Sans 10.5";
    }
}

void style_title(const Glib::RefPtr<Pango::Layout>& lay, const model::Idea& i) {
    lay->set_font_description(Pango::FontDescription(font_for(i.kind)));
    lay->set_width(kWrap * PANGO_SCALE);
    lay->set_wrap(Pango::WrapMode::WORD_CHAR);
    lay->set_alignment(Pango::Alignment::CENTER);
    lay->set_height(-4);   // at most four lines, then an ellipsis
    lay->set_ellipsize(Pango::EllipsizeMode::END);
}

cv::Size text_size(const Glib::RefPtr<Pango::Layout>& lay) {
    int w = 0, h = 0;
    lay->get_pixel_size(w, h);
    // The layout's logical width is the wrap width when it wraps; use ink.
    Pango::Rectangle ink, logical;
    lay->get_pixel_extents(ink, logical);
    w = std::min(w, std::max(ink.get_width(), 1) + 2);
    return {double(w), double(h)};
}

cv::Size block_size(const Glib::RefPtr<Pango::Layout>& lay, model::Shape shape, const Picture& pic) {
    return cv::block_for(text_size(lay), shape, pic.size());
}

void picture(const Cairo::RefPtr<Cairo::Context>& cr, const Picture& p, const cv::Rect& r, double radius, double a) {
    if (!p || r.w <= 0 || r.h <= 0) return;
    cr->save();
    rounded(cr, r, radius);
    cr->clip();
    cr->translate(r.x, r.y);
    cr->scale(r.w / p.surf->get_width(), r.h / p.surf->get_height());
    cr->set_source(p.surf, 0, 0);
    // Smooth when scaled down a lot (a photo into a thumb at low zoom).
    auto pat = cr->get_source();
    if (auto sp = std::dynamic_pointer_cast<Cairo::SurfacePattern>(pat)) sp->set_filter(Cairo::SurfacePattern::Filter::GOOD);
    cr->paint_with_alpha(a);
    cr->restore();
}

void block(const Cairo::RefPtr<Cairo::Context>& cr, const model::Idea& i, const cv::Rect& b,
           const Glib::RefPtr<Pango::Layout>& lay, const BlockLook& look) {
    const Rgb col = kind_colour(i);
    const bool sel = look.selected, hov = look.hovered;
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
    cr->set_line_width((sel ? 2.2 : 1.3) * look.line);
    cr->stroke();

    const auto parts = cv::block_parts(b, text_size(lay), look.picture.size());
    if (look.picture) {
        picture(cr, look.picture, parts.thumb, 6, look.dimmed ? 0.75 : 1.0);
        rounded(cr, parts.thumb, 6);
        set(cr, mix(col, kText, 0.3), 0.5);
        cr->set_line_width(1.0 * look.line);
        cr->stroke();
    }

    int lw, lh;
    lay->get_pixel_size(lw, lh);
    set(cr, kText, look.dimmed ? 0.7 : 1.0);
    // The layout is a centred column lay->get_width() wide (wider than the
    // text): centre the COLUMN on the block, not the text.
    cr->move_to(b.cx() - lay->get_width() / PANGO_SCALE / 2.0, parts.title_cy - lh / 2.0);
    lay->show_in_cairo_context(cr);
}

// ── s008: the hint card, one look for both views ────────────────────────────

Glib::ustring hint_markup(const model::Map& m, const model::Idea& i, const char* edit_hint) {
    std::string kind = std::string(model::kind_name(i.kind)) + (i.kind_auto ? " (guessed)" : "");
    Glib::ustring body = "<b>" + Glib::Markup::escape_text(i.title.empty() ? "Untitled" : i.title) + "</b>\n" +
                         "<span size='small' alpha='70%'>" + Glib::Markup::escape_text(kind);
    if (const auto* c = m.idea(i.container))
        body += " · in “" + Glib::Markup::escape_text(c->title) + "”";
    if (i.kind == model::Kind::Container)
        body += " · " + std::to_string(m.members(i.id).size()) + " inside";
    body += "</span>";
    if (!i.notes.empty()) body += "\n\n" + Glib::Markup::escape_text(i.notes);
    std::string names;
    int n = 0;
    for (const auto& nb : m.neighbours(i.id)) {
        const auto* o = m.idea(nb);
        if (!o) continue;
        if (n++ == 6) { names += ", …"; break; }
        names += (names.empty() ? "" : ", ") + (o->title.empty() ? std::string("Untitled") : o->title);
    }
    if (!names.empty())
        body += "\n\n<span size='small' alpha='70%'>Threads:</span> " + Glib::Markup::escape_text(names);
    if (i.notes.empty() && names.empty() && i.kind != model::Kind::Container && edit_hint)
        body += "\n\n<span size='small' alpha='55%'>" + Glib::Markup::escape_text(edit_hint) + "</span>";
    return body;
}

void style_hint(const Glib::RefPtr<Pango::Layout>& lay) {
    lay->set_width(240 * PANGO_SCALE);
    lay->set_wrap(Pango::WrapMode::WORD_CHAR);
    lay->set_height(-14);
    lay->set_ellipsize(Pango::EllipsizeMode::END);
}

cv::Size hint_size(const Glib::RefPtr<Pango::Layout>& lay, const Picture& pic) {
    int lw = 0, lh = 0;
    lay->get_pixel_size(lw, lh);
    double w = lw, h = lh;
    if (pic) {
        w = std::max(w, pic.w);
        h += pic.h + 10;
    }
    return {w + 2 * kHintPad, h + 2 * kHintPad};
}

void hint_card(const Cairo::RefPtr<Cairo::Context>& cr, const cv::Rect& card, const model::Idea& i,
               const Glib::RefPtr<Pango::Layout>& lay, const Picture& pic) {
    rounded(cr, {card.x + 2, card.y + 4, card.w, card.h}, 10);   // shadow
    cr->set_source_rgba(0, 0, 0, 0.35);
    cr->fill();
    rounded(cr, card, 10);
    cr->set_source_rgba(0.14, 0.15, 0.18, 0.97);
    cr->fill_preserve();
    set(cr, kind_colour(i), 0.55);
    cr->set_line_width(1);
    cr->stroke();
    double ty = card.y + kHintPad;
    if (pic) {   // s014: the expanded picture on top, centred in the card
        const cv::Rect r{card.cx() - pic.w / 2, ty, pic.w, pic.h};
        picture(cr, pic, r, 6);
        ty += pic.h + 10;
    }
    set(cr, kText);
    cr->move_to(card.x + kHintPad, ty);
    lay->show_in_cairo_context(cr);
}

}  // namespace noodle::paint
