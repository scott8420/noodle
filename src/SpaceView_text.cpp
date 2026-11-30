#include "SpaceView.hpp"
#include "ImageStore.hpp"
#include "BlockPaint.hpp"

#include <cairomm/surface.h>

#include <algorithm>
#include <cmath>
#include <vector>

// SpaceView_text.cpp -- Pango -> texture cache (index: SpaceView.hpp).
//
// Each idea's face is the canvas's own block (paint::block: shape, kind
// colour, title), painted once into an image at 2x and uploaded as a
// billboard texture. It is painted again only when what it shows changes
// (title, kind, shape, colour, selected, hovered) -- face_key() is that list.
// Called from on_render only: the GL context is current there.

namespace noodle {

namespace {
constexpr double kPxPerUnit = 100;   // same as SpaceView.cpp: canvas px -> world units
constexpr double kScale = 2;         // texture px per canvas px (crisp up close)
constexpr double kMargin = 8;        // canvas px around the block: room for the halo
}

std::string SpaceView::face_key(const model::Idea& i) const {
    std::string k = i.title + "|" + std::string(model::kind_name(i.kind)) + "|" +
                    std::string(model::shape_name(i.shape)) + "|";
    if (i.colour) k += std::to_string(i.colour->r) + "," + std::to_string(i.colour->g) + "," + std::to_string(i.colour->b);
    k += "|" + images().key(i);   // s014: its picture
    if (std::find(m_sel.begin(), m_sel.end(), i.id) != m_sel.end()) k += "|sel";
    if (m_hover == i.id) k += "|hov";
    return k;
}

const SpaceView::Face& SpaceView::face(const model::Idea& i, bool label) {
    auto& cache = label ? m_labels : m_faces;
    Face& f = cache[i.id];
    const std::string key = face_key(i);
    if (f.tex && f.key == key) return f;

    auto lay = create_pango_layout(i.title.empty() ? Glib::ustring("Untitled") : Glib::ustring(i.title));
    paint::style_title(lay, i);
    const paint::Picture pic = images().thumb(i);   // s014
    const auto sz = paint::block_size(lay, i.shape, pic);
    const double cw = sz.w + 2 * kMargin, ch = sz.h + 2 * kMargin;
    const int pw = std::max(1, int(std::ceil(cw * kScale))), ph = std::max(1, int(std::ceil(ch * kScale)));

    auto surf = Cairo::ImageSurface::create(Cairo::Surface::Format::ARGB32, pw, ph);
    {
        auto cr = Cairo::Context::create(surf);
        cr->scale(kScale, kScale);
        paint::BlockLook look;
        look.selected = key.find("|sel") != std::string::npos;
        look.hovered = key.ends_with("|hov");
        look.line = 1.2;
        look.picture = pic;
        paint::block(cr, i, {kMargin, kMargin, sz.w, sz.h}, lay, look);
    }
    surf->flush();

    // Cairo is premultiplied BGRA in memory (little-endian ARGB32); GL wants
    // RGBA -- swap R and B, keep it premultiplied (the blend is ONE, 1 - a).
    std::vector<unsigned char> px(std::size_t(pw) * ph * 4);
    const unsigned char* src = surf->get_data();
    const int stride = surf->get_stride();
    for (int y = 0; y < ph; ++y)
        for (int x = 0; x < pw; ++x) {
            const unsigned char* s = src + y * stride + x * 4;
            unsigned char* d = px.data() + (std::size_t(y) * pw + x) * 4;
            d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = s[3];
        }

    if (!f.tex) glGenTextures(1, &f.tex);
    glBindTexture(GL_TEXTURE_2D, f.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, pw, ph, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    f.key = key;
    f.w = cw / kPxPerUnit;
    f.h = ch / kPxPerUnit;
    return f;
}

// M5 (R3.6, "full text close"): the idea's notes on a small dark card that
// hangs under its face when the block is big on screen. Up to six lines,
// wrapped to the block's text column, ellipsized. nullptr: no notes.
const SpaceView::Face* SpaceView::notes_face(const model::Idea& i) {
    if (i.notes.empty()) return nullptr;
    Face& f = m_notes[i.id];
    if (f.tex && f.key == i.notes) return &f;

    auto lay = create_pango_layout(Glib::ustring(i.notes));
    Pango::FontDescription fd("Sans 8.5");
    lay->set_font_description(fd);
    lay->set_width(int(paint::kWrap * PANGO_SCALE));
    lay->set_wrap(Pango::WrapMode::WORD_CHAR);
    lay->set_ellipsize(Pango::EllipsizeMode::END);
    lay->set_height(-6);   // at most six lines
    int tw = 0, th = 0;
    lay->get_pixel_size(tw, th);
    constexpr double kPad = 7;
    const double cw = tw + 2 * kPad + 2 * kMargin, ch = th + 2 * kPad + 2 * kMargin;
    const int pw = std::max(1, int(std::ceil(cw * kScale))), ph = std::max(1, int(std::ceil(ch * kScale)));

    auto surf = Cairo::ImageSurface::create(Cairo::Surface::Format::ARGB32, pw, ph);
    {
        auto cr = Cairo::Context::create(surf);
        cr->scale(kScale, kScale);
        const model::canvas::Rect card{kMargin, kMargin, tw + 2 * kPad, th + 2 * kPad};
        paint::rounded(cr, card, 6);
        paint::set(cr, paint::kBg, 0.86);
        cr->fill_preserve();
        paint::set(cr, paint::kind_colour(i), 0.55);
        cr->set_line_width(1);
        cr->stroke();
        paint::set(cr, paint::kText, 0.88);
        cr->move_to(kMargin + kPad, kMargin + kPad);
        lay->show_in_cairo_context(cr);
    }
    surf->flush();

    std::vector<unsigned char> px(std::size_t(pw) * ph * 4);
    const unsigned char* src = surf->get_data();
    const int stride = surf->get_stride();
    for (int y = 0; y < ph; ++y)
        for (int x = 0; x < pw; ++x) {
            const unsigned char* sp = src + y * stride + x * 4;
            unsigned char* d = px.data() + (std::size_t(y) * pw + x) * 4;
            d[0] = sp[2]; d[1] = sp[1]; d[2] = sp[0]; d[3] = sp[3];
        }
    if (!f.tex) glGenTextures(1, &f.tex);
    glBindTexture(GL_TEXTURE_2D, f.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, pw, ph, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    f.key = i.notes;
    f.w = cw / kPxPerUnit;
    f.h = ch / kPxPerUnit;
    return &f;
}

void SpaceView::drop_faces() {
    for (auto* cache : {&m_faces, &m_labels, &m_notes}) {
        for (auto& [id, f] : *cache)
            if (f.tex) glDeleteTextures(1, &f.tex);
        cache->clear();
    }
    if (m_hint_face.tex) glDeleteTextures(1, &m_hint_face.tex);
    m_hint_face = {};
}

// M6: the hint card (R1.5), the canvas's own (paint::hint_card), painted at
// the screen's scale into a texture and drawn on top of the scene in screen
// space (SpaceView_render.cpp draw_hint). Redone when what it says changes.
const SpaceView::Face* SpaceView::hint_face(const model::Idea& i) {
    const Glib::ustring markup = paint::hint_markup(m_map, i, "F2 to edit");
    const int sf = std::max(1, get_scale_factor());
    const std::string key = std::string(markup) + "|" + std::to_string(sf) + "|" + images().key(i);
    Face& f = m_hint_face;
    if (f.tex && f.key == key) return &f;

    auto lay = create_pango_layout("");
    lay->set_markup(markup);
    paint::style_hint(lay);
    const paint::Picture pic = images().card(i);   // s014: the expanded picture
    const auto cs = paint::hint_size(lay, pic);
    const double cw = cs.w, ch = cs.h;
    const double tw = cw + 2 * kHintMargin, th = ch + 2 * kHintMargin;
    const int pw = std::max(1, int(std::ceil(tw * sf))), ph = std::max(1, int(std::ceil(th * sf)));
    auto surf = Cairo::ImageSurface::create(Cairo::Surface::Format::ARGB32, pw, ph);
    {
        auto cr = Cairo::Context::create(surf);
        cr->scale(sf, sf);
        paint::hint_card(cr, {kHintMargin, kHintMargin, cw, ch}, i, lay, pic);
    }
    surf->flush();
    std::vector<unsigned char> px(std::size_t(pw) * ph * 4);
    const unsigned char* src = surf->get_data();
    const int stride = surf->get_stride();
    for (int y = 0; y < ph; ++y)
        for (int x = 0; x < pw; ++x) {
            const unsigned char* sp = src + y * stride + x * 4;
            unsigned char* d = px.data() + (std::size_t(y) * pw + x) * 4;
            d[0] = sp[2]; d[1] = sp[1]; d[2] = sp[0]; d[3] = sp[3];
        }
    if (!f.tex) glGenTextures(1, &f.tex);
    glBindTexture(GL_TEXTURE_2D, f.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, pw, ph, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    f.key = key;
    f.w = tw;
    f.h = th;
    return &f;
}

}  // namespace noodle
