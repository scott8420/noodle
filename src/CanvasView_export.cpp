#include "CanvasView.hpp"
#include "BlockPaint.hpp"
#include "Log.hpp"

#include <cairomm/context.h>
#include <cairomm/surface.h>

#include <algorithm>
#include <cmath>

// CanvasView_export.cpp -- s012 (M8): the canvas as a picture file.
//
// The whole map, not the window: the box round every placed idea
// (model::canvas::extent) plus a margin, drawn by the same frame / thread /
// block painters as on screen, at zoom 1. What is only for working -- the
// selection, hover, the hint card, the dot grid, a drag -- is left out. The
// canvas's own filter applies (you export the canvas you see).
// docs/import-export.md has the calls (#8 - #11).

namespace noodle {

using namespace paint;

std::string CanvasView::export_picture(const std::string& path, Picture kind) {
    const auto& s = scene();   // where things settle (not mid-glide)
    if (s.box.empty()) return "The canvas is empty: nothing to draw.";
    const model::canvas::Rect r = model::canvas::extent(s, kExportPad);

    // What is only for working, put aside for the length of the draw.
    const auto sel = m_sel;
    const auto sel_thread = m_sel_thread;
    const auto hover = m_hover, hover_thread = m_hover_thread;
    m_sel.clear();
    m_sel_thread.clear();
    m_hover.clear();
    m_hover_thread.clear();
    m_zoom_override = 1;
    m_paint = &s;

    std::string error;
    try {
        Cairo::RefPtr<Cairo::Surface> surf;
        double scale = 1;
        if (kind == Picture::Png) {
            // Cairo's image limit is 32767 a side; keep well inside it.
            scale = std::min(kPngScale, 16000.0 / std::max(r.w, r.h));
            surf = Cairo::ImageSurface::create(Cairo::Surface::Format::ARGB32, int(std::ceil(r.w * scale)),
                                               int(std::ceil(r.h * scale)));
        } else if (kind == Picture::Svg) {
            surf = Cairo::SvgSurface::create(path, r.w, r.h);
        } else {
            surf = Cairo::PdfSurface::create(path, r.w, r.h);
        }
        auto cr = Cairo::Context::create(surf);
        cr->scale(scale, scale);

        // The canvas's dark ground and its vignette, over the picture.
        set(cr, kBg);
        cr->paint();
        auto g = Cairo::RadialGradient::create(r.w / 2, r.h / 2, 0, r.w / 2, r.h / 2, std::hypot(r.w, r.h) / 2);
        g->add_color_stop_rgba(0, 1, 1, 1, 0.035);
        g->add_color_stop_rgba(1, 0, 0, 0, 0.0);
        cr->set_source(g);
        cr->paint();

        cr->translate(-r.x, -r.y);
        for (const auto& f : s.frames) if (const auto* c = m_map.idea(f)) draw_frame(cr, *c);
        for (const auto* th : m_map.threads()) draw_thread(cr, *th);
        for (const auto& b : s.blocks) if (const auto* i = m_map.idea(b)) draw_block(cr, *i);

        cr.reset();   // the context lets go of the surface before it finishes
        if (kind == Picture::Png) std::static_pointer_cast<Cairo::ImageSurface>(surf)->write_to_png(path);
        surf->finish();
        if (const auto st = cairo_surface_status(surf->cobj()); st != CAIRO_STATUS_SUCCESS)
            error = cairo_status_to_string(st);
    } catch (const std::exception& e) {
        error = e.what();
    }

    m_paint = nullptr;
    m_zoom_override = 0;
    m_sel = sel;
    m_sel_thread = sel_thread;
    m_hover = hover;
    m_hover_thread = hover_thread;

    if (auto lg = log::get(log::Area::Io)) {
        if (error.empty()) lg->info("canvas export {:.0f}x{:.0f} -> {}", r.w, r.h, path);
        else lg->error("canvas export -> {}: {}", path, error);
    }
    return error.empty() ? std::string() : "Can't write " + path + ": " + error;
}

}  // namespace noodle
