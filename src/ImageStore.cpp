#include "ImageStore.hpp"
#include "Log.hpp"
#include "model/CanvasGeom.hpp"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gdkmm/pixbuf.h>
#include <glibmm/error.h>

#include <algorithm>
#include <cmath>

// ImageStore.cpp -- see the header.

namespace noodle {

namespace fs = std::filesystem;
namespace cv = model::canvas;

namespace {
constexpr double kPx = 2;   // pixels per canvas px in the cached picture
}

ImageStore& images() {
    static ImageStore s;
    return s;
}

void ImageStore::set_root(fs::path dir) {
    if (dir == m_root) return;
    m_root = std::move(dir);
    m_cache.clear();
}

fs::path ImageStore::file(const model::Idea& i) const {
    if (!i.image || m_root.empty()) return {};
    return m_root / i.image->path;
}

std::string ImageStore::key(const model::Idea& i) const {
    if (!i.image) return {};
    const fs::path f = file(i);
    std::error_code ec;
    const auto t = fs::last_write_time(f, ec);
    return f.string() + "@" + (ec ? std::string("-") : std::to_string(t.time_since_epoch().count()));
}

paint::Picture ImageStore::thumb(const model::Idea& i) { return load(i, cv::kThumbMaxW, cv::kThumbMaxH); }
paint::Picture ImageStore::card(const model::Idea& i) { return load(i, cv::kCardImgW, cv::kCardImgH); }

bool ImageStore::missing(const model::Idea& i) { return i.image && !thumb(i); }

paint::Picture ImageStore::load(const model::Idea& i, double max_w, double max_h) {
    const fs::path f = file(i);
    if (f.empty()) return {};
    std::error_code ec;
    const auto mtime = fs::last_write_time(f, ec);
    if (ec) return {};   // not there (reported at open; the editor says so too)
    const std::string k = f.string() + "|" + std::to_string(int(max_w));
    if (auto it = m_cache.find(k); it != m_cache.end() && it->second.mtime == mtime) return it->second.pic;

    Entry e;
    e.mtime = mtime;
    try {
        int iw = 0, ih = 0;
        gdk_pixbuf_get_file_info(f.c_str(), &iw, &ih);
        const cv::Size s = cv::thumb_fit(iw, ih, max_w, max_h);
        if (s.w > 0) {
            const int pw = std::max(1, int(std::lround(s.w * kPx))), ph = std::max(1, int(std::lround(s.h * kPx)));
            auto pb = Gdk::Pixbuf::create_from_file(f.string(), pw, ph, false);
            if (pb && pb->get_bits_per_sample() == 8) {
                const int w = pb->get_width(), h = pb->get_height(), n = pb->get_n_channels();
                const bool alpha = pb->get_has_alpha();
                const int sstride = pb->get_rowstride();
                const guint8* src = pb->get_pixels();
                auto surf = Cairo::ImageSurface::create(Cairo::Surface::Format::ARGB32, w, h);
                surf->flush();
                unsigned char* dst = surf->get_data();
                const int dstride = surf->get_stride();
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x) {
                        const guint8* p = src + y * sstride + x * n;
                        const unsigned a = alpha ? p[3] : 255;
                        // Cairo: premultiplied, native-endian ARGB -> B G R A in memory.
                        guint32 v = (a << 24) | ((p[0] * a / 255) << 16) | ((p[1] * a / 255) << 8) | (p[2] * a / 255);
                        *reinterpret_cast<guint32*>(dst + y * dstride + x * 4) = v;
                    }
                surf->mark_dirty();
                e.pic = {surf, s.w, s.h};
            }
        }
    } catch (const Glib::Error& err) {
        if (auto lg = log::get(log::Area::Io)) lg->warn("image '{}': {}", f.string(), err.what());
    }
    m_cache[k] = e;
    return e.pic;
}

}  // namespace noodle
