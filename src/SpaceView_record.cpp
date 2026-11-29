#include "SpaceView.hpp"
#include "BlockPaint.hpp"
#include "Log.hpp"

#include <glibmm/main.h>
#include <glibmm/spawn.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

// SpaceView_record.cpp -- s013 (M9): the fly-through. The path is
// model::space::tour (selftested); this file renders it, a frame per GTK
// frame, into a target of its own at the video's size, reads each frame back
// and hands it to core::Recorder, which pipes it to ffmpeg. Nothing here is a
// step: the camera, scope and selection are put back when it ends.
// (docs/folio-and-flythrough.md)

namespace noodle {

namespace sp = model::space;

int SpaceView::view_w() const { return m_rec ? m_rec->w : std::max(get_width(), 1); }
int SpaceView::view_h() const { return m_rec ? m_rec->h : std::max(get_height(), 1); }

std::string SpaceView::record(const std::string& path, const VideoOptions& o,
                              std::function<void(bool, const std::string&)> done) {
    if (m_rec) return "A fly-through is already being made.";
    if (!m_gl_ok) return "The 3D view isn't available on this computer, so there is nothing to film.";
    const std::string ffmpeg = core::find_program("ffmpeg");
    if (ffmpeg.empty())
        return "Making a video needs ffmpeg, and it isn't installed.\n\n"
               "Fedora: sudo dnf install ffmpeg-free\nUbuntu: sudo apt install ffmpeg\n(./build.sh installs it too.)";
    std::string listing, errs;
    int status = 0;
    try {
        Glib::spawn_sync("", std::vector<std::string>{ffmpeg, "-hide_banner", "-encoders"},
                         Glib::SpawnFlags::DEFAULT, {}, &listing, &errs, &status);
    } catch (const Glib::Error& e) {
        return "Can't run ffmpeg: " + std::string(e.what());
    }
    core::VideoSpec spec;
    spec.encoder = core::pick_encoder(listing);
    if (spec.encoder.empty())
        return "This ffmpeg can't write WebM video (it has no VP9, VP8 or AV1 encoder).";
    spec.width = std::max(16, o.width) & ~1;
    spec.height = std::max(16, o.height) & ~1;
    spec.fps = std::clamp(o.fps, 1, 120);

    auto r = std::make_unique<Rec>();
    r->path = path;
    r->w = spec.width;
    r->h = spec.height;
    r->fps = spec.fps;
    r->done = std::move(done);
    std::string why;
    if (!r->enc.start(core::ffmpeg_args(ffmpeg, spec, path), &why)) return "Can't start ffmpeg: " + why;

    // Set the view up for filming: the whole map (not a container's inside),
    // still (no tween, no fly, nothing selected or pointed at).
    stop_tween();
    set_flying(false);
    r->saved_scope = m_scope;
    r->saved_sel = m_sel;
    m_scope.clear();
    m_sel.clear();
    m_hover.clear();
    m_hint.clear();
    r->saved_cam = cam();   // the map's own camera now (scope cleared)
    m_rec = std::move(r);   // from here view_w / view_h / aspect() are the video's

    // The overview: the view's own angle, framed for the video's shape.
    const sp::Scene& s = scene();
    const model::Camera ov = fitted();
    sp::TourOptions to;
    to.aspect = double(m_rec->w) / m_rec->h;
    m_rec->tour = sp::tour(m_map, s, m_mode, ov, to);
    m_rec->frames = m_rec->tour.frames(m_rec->fps);
    if (auto lg = log::get(log::Area::Space))
        lg->info("fly-through: {} stops, {:.1f} s, {} frames {}x{} @{} ({}) -> {}", m_rec->tour.stops.size(),
                 m_rec->tour.seconds, m_rec->frames, m_rec->w, m_rec->h, m_rec->fps, spec.encoder, path);
    queue_render();
    return {};
}

double SpaceView::record_progress() const {
    if (!m_rec) return 0;
    // The frames are most of the work; the encoder's last seconds the rest.
    const double made = double(m_rec->frame) / std::max(1, m_rec->frames);
    return m_rec->finishing ? 0.97 : 0.95 * made;
}

std::string SpaceView::record_status() const {
    if (!m_rec) return {};
    if (m_rec->finishing) return "Finishing the video…";
    char buf[96];
    std::snprintf(buf, sizeof buf, "Frame %d of %d  (%.0f of %.0f seconds)", m_rec->frame, m_rec->frames,
                  m_rec->frame / double(m_rec->fps), m_rec->tour.seconds);
    return buf;
}

bool SpaceView::record_frame() {
    Rec& r = *m_rec;
    if (r.finishing || r.gl_failed) return false;
    if (r.enc.busy()) return false;   // the encoder is behind: show the last frame again
    if (!r.enc.running()) return false;

    if (!r.fbo) {
        GLint max_tex = 0, max_rb = 0, max_vp[2] = {0, 0};
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex);
        glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &max_rb);
        glGetIntegerv(GL_MAX_VIEWPORT_DIMS, max_vp);
        const int cap = std::min({int(max_tex), int(max_rb), int(max_vp[0]), int(max_vp[1])});
        bool ok = r.w <= cap && r.h <= cap;
        if (ok) {
            glGenTextures(1, &r.tex);
            glBindTexture(GL_TEXTURE_2D, r.tex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, r.w, r.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glBindTexture(GL_TEXTURE_2D, 0);
            glGenFramebuffers(1, &r.fbo);
            glBindFramebuffer(GL_FRAMEBUFFER, r.fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, r.tex, 0);
            ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        }
        if (!ok) {
            r.gl_failed = true;
            const std::string why = "The graphics driver could not make a " + std::to_string(r.w) + " x " +
                                    std::to_string(r.h) + " picture to film into.";
            Glib::signal_timeout().connect_once([this, why] { end_recording(false, why); }, 0);
            return false;
        }
    }

    // This frame's camera, from the tour; the drift / pulse clock is the
    // frame count (seconds()).
    cam() = r.tour.at(r.frame / double(r.fps));
    const GLint vp[4] = {0, 0, r.w, r.h};
    glBindFramebuffer(GL_FRAMEBUFFER, r.fbo);
    glViewport(0, 0, r.w, r.h);
    glClearColor(float(paint::kBg.r), float(paint::kBg.g), float(paint::kBg.b), 1);
    glClear(GL_COLOR_BUFFER_BIT);
    draw_scene(GLint(r.fbo), vp);
    glBindFramebuffer(GL_FRAMEBUFFER, r.fbo);
    std::vector<unsigned char> px(std::size_t(r.w) * r.h * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, r.w, r.h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    if (!r.enc.push(std::move(px))) {
        // The encoder stopped taking frames: it failed. finish() says why.
        r.finishing = true;
    } else {
        ++r.frame;
        if (r.frame >= r.frames) r.finishing = true;
    }
    if (r.finishing) {
        // ffmpeg's last seconds (flushing the encoder) off the main loop; a
        // timeout polls for the end -- never an idle, which starves while
        // Space animates (s009).
        r.finisher = std::thread([&r] {
            r.enc_ok = r.enc.finish(&r.enc_why);
            r.finished = true;
        });
        r.poll = Glib::signal_timeout().connect([this] {
            if (!m_rec || !m_rec->finished) return bool(m_rec);
            m_rec->finisher.join();
            const bool ok = m_rec->enc_ok && m_rec->frame >= m_rec->frames;
            std::string why = m_rec->enc_why;
            if (!ok && why.empty()) why = "The encoder stopped early.";
            end_recording(ok, ok ? std::string() : why);
            return false;
        }, 100);
    }
    return true;
}

void SpaceView::show_recording(GLint screen_fb, const GLint viewport[4]) {
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(screen_fb));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glClearColor(float(paint::kBg.r) * 0.6f, float(paint::kBg.g) * 0.6f, float(paint::kBg.b) * 0.6f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!m_rec || !m_rec->fbo || m_rec->frame == 0) return;
    // The last frame, as large as fits, letterboxed.
    const int vw = viewport[2], vh = viewport[3];
    const double k = std::min(vw / double(m_rec->w), vh / double(m_rec->h));
    const int dw = int(m_rec->w * k), dh = int(m_rec->h * k);
    const int dx = viewport[0] + (vw - dw) / 2, dy = viewport[1] + (vh - dh) / 2;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_rec->fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(screen_fb));
    glBlitFramebuffer(0, 0, m_rec->w, m_rec->h, dx, dy, dx + dw, dy + dh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(screen_fb));
}

void SpaceView::cancel_recording() {
    if (!m_rec) return;
    m_rec->enc.cancel();
    if (m_rec->finisher.joinable()) m_rec->finisher.join();
    std::error_code ec;
    std::filesystem::remove(m_rec->path, ec);   // half a video is no video
    if (auto lg = log::get(log::Area::Space)) lg->info("fly-through: cancelled at frame {}", m_rec->frame);
    end_recording(false, {});
}

void SpaceView::end_recording(bool ok, const std::string& why) {
    if (!m_rec) return;
    std::unique_ptr<Rec> r = std::move(m_rec);   // view_w / view_h are the widget's again
    r->poll.disconnect();
    if (!ok && r->enc.running()) r->enc.cancel();
    if (r->finisher.joinable()) r->finisher.join();
    if (!ok && !why.empty()) {
        std::error_code ec;
        std::filesystem::remove(r->path, ec);
    }
    if (get_realized()) {
        make_current();
        if (r->fbo) glDeleteFramebuffers(1, &r->fbo);
        if (r->tex) glDeleteTextures(1, &r->tex);
    }
    // Put the view back as it was.
    cam() = r->saved_cam;
    m_scope = r->saved_scope;
    m_sel = r->saved_sel;
    queue_render();
    if (auto lg = log::get(log::Area::Space)) {
        if (ok) lg->info("fly-through: {} frames -> {}", r->frame, r->path);
        else if (!why.empty()) lg->warn("fly-through failed: {}", why);
    }
    if (r->done) r->done(ok, why);
}

}  // namespace noodle
