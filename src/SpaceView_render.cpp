#include "SpaceView.hpp"
#include "core/Prefs.hpp"
#include "BlockPaint.hpp"
#include "Log.hpp"
#include "model/SpaceWow.hpp"

#include <cairomm/surface.h>
#include <glibmm/main.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

// SpaceView_render.cpp -- the passes (index: SpaceView.hpp). Painter's order,
// bottom -> top, no depth buffer (everything is translucent):
//   background   a full-screen triangle: the canvas's dark, lifted in the middle
//   containers   translucent spheres (an impostor: a camera-facing quad whose
//                fragment shader draws a ball with a bright rim), far first,
//                each with its banner on top
//   ribbons      threads as camera-facing strips along the lifted Bezier,
//                width by weight, colour blended end to end (R6.2), the
//                selection's threads glowing, the rest dimmed while one is held
//   blocks       billboards (the canvas's own block as a texture), far first,
//                faded by hop (R4.1, R4.6) and a little by depth
// M5 (s007): level of detail by size on screen (R3.6) -- a far block is a dot
// of its kind's colour, a near one its face, a close one its face and a notes
// card; a container too small on screen shows its banner only, its members
// fade in as it nears and ribbons to them are pulled into it. Inside a scope
// (a container you flew into) everything outside it is faint (R3.5).
// One VAO, one stream VBO; each pass uploads its vertices and draws.
// M6 (s008), the wow pass, on top:
//   depth of field  each billboard samples its texture with a LOD bias by how
//                   far it is from the focused depth (sp::dof_blur): the
//                   faces are mipmapped, so off-focus ideas soften (R4.1).
//                   What is selected or pointed at stays sharp.
//   glow (bloom)    while the scene draws, what glows is collected: ribbons at
//                   their glow level (sp::thread_glow, the select pulse), far
//                   dots, an aura round each idea in its colour (brighter when
//                   held), selected containers. It is drawn at half size into
//                   its own target, blurred (two separable gaussian rounds),
//                   and added over the scene. NOODLE_GLOW=0 turns it off; a
//                   target that will not complete turns it off and says so.
//   motion          positions are drawn(): the orbit-and-settle glide plus
//                   the idle drift; a new idea is drawn at its bloom size.
//   hint card       last, in screen space (an ortho pass of the billboard
//                   program), next to the idea's box on screen.

namespace noodle {

namespace sp = model::space;
using model::Uuid;

namespace {

constexpr float kFovY = 0.785398163f;   // 45 degrees, as SpaceView_camera.cpp

// Attribute slots, shared by every program (bound before link).
enum : GLuint { A0 = 0, A1 = 1, A2 = 2, A3 = 3 };

const char* kBgVs = R"(
out vec2 vUv;
void main() {
    vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
    vUv = p * 0.5 + 0.5;
    gl_Position = vec4(p, 0.0, 1.0);
})";
const char* kBgFs = R"(
in vec2 vUv;
out vec4 frag;
uniform vec3 uBg;
void main() {
    float d = length(vUv - vec2(0.5, 0.55));
    vec3 c = uBg + vec3(0.045, 0.05, 0.065) * (1.0 - smoothstep(0.0, 0.8, d));
    frag = vec4(c, 1.0);
})";

// Billboard: a0 centre, a1 corner (world units along right / up), a2 uv,
// a3 (alpha, LOD bias -- M6 depth of field).
const char* kBillVs = R"(
in vec3 a0; in vec2 a1; in vec2 a2; in vec2 a3;
uniform mat4 uVP; uniform vec3 uRight; uniform vec3 uUp;
out vec2 vUv; out float vAlpha; out float vBias;
void main() {
    vec3 p = a0 + uRight * a1.x + uUp * a1.y;
    vUv = a2; vAlpha = a3.x; vBias = a3.y;
    gl_Position = uVP * vec4(p, 1.0);
})";
const char* kBillFs = R"(
in vec2 vUv; in float vAlpha; in float vBias;
out vec4 frag;
uniform sampler2D uTex;
void main() { frag = texture(uTex, vUv, vBias) * vAlpha; })";

// M6 glow: a full-screen triangle (as the background) that blurs one way
// (9 taps folded into 5 linear fetches), and one that adds the glow over the
// scene. Both read a premultiplied texture.
const char* kBlurFs = R"(
in vec2 vUv;
out vec4 frag;
uniform sampler2D uTex; uniform vec2 uStep;
void main() {
    vec4 c = texture(uTex, vUv) * 0.2270270270;
    c += (texture(uTex, vUv + uStep * 1.3846153846) + texture(uTex, vUv - uStep * 1.3846153846)) * 0.3162162162;
    c += (texture(uTex, vUv + uStep * 3.2307692308) + texture(uTex, vUv - uStep * 3.2307692308)) * 0.0702702703;
    frag = c;
})";
const char* kAddFs = R"(
in vec2 vUv;
out vec4 frag;
uniform sampler2D uTex; uniform float uStrength;
void main() { vec4 c = texture(uTex, vUv) * uStrength; frag = vec4(c.rgb, 0.0); })";

// Ribbon: a0 position, a1 rgba (straight alpha), a2.x across the strip (-1..1).
const char* kRibbonVs = R"(
in vec3 a0; in vec4 a1; in vec2 a2;
uniform mat4 uVP;
out vec4 vCol; out float vAcross;
void main() { vCol = a1; vAcross = a2.x; gl_Position = uVP * vec4(a0, 1.0); })";
const char* kRibbonFs = R"(
in vec4 vCol; in float vAcross;
out vec4 frag;
void main() {
    float a = vCol.a * (1.0 - smoothstep(0.3, 1.0, abs(vAcross)));
    frag = vec4(vCol.rgb * a, a);
})";

// Ball impostor: a0 centre, a1 corner (-1..1), a2.x radius, a3 rgba.
const char* kBallVs = R"(
in vec3 a0; in vec2 a1; in vec2 a2; in vec4 a3;
uniform mat4 uVP; uniform vec3 uRight; uniform vec3 uUp;
out vec2 vC; out vec4 vCol;
// (uSolid: 0 = a glass ball with a rim, 1 = a solid dot -- the far LOD)
void main() {
    vC = a1; vCol = a3;
    gl_Position = uVP * vec4(a0 + (uRight * a1.x + uUp * a1.y) * a2.x, 1.0);
})";
const char* kBallFs = R"(
in vec2 vC; in vec4 vCol;
out vec4 frag;
uniform float uSolid;
void main() {
    float r2 = dot(vC, vC);
    if (r2 > 1.0) discard;
    float rim = pow(r2, 3.0);
    float body = mix(0.10 + 0.55 * rim, 1.0 - 0.35 * r2, uSolid);
    float a = vCol.a * body * (1.0 - smoothstep(mix(0.94, 0.55, uSolid), 1.0, r2));
    frag = vec4(vCol.rgb * a, a);
})";

GLuint compile(GLenum type, const std::string& src, std::string& err) {
    GLuint s = glCreateShader(type);
    const char* p = src.c_str();
    glShaderSource(s, 1, &p, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        err = log;
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint program(bool es, const char* vs, const char* fs, const char* name) {
    const std::string head = es ? "#version 300 es\nprecision highp float;\n" : "#version 330 core\n";
    std::string err;
    GLuint v = compile(GL_VERTEX_SHADER, head + vs, err);
    GLuint f = v ? compile(GL_FRAGMENT_SHADER, head + fs, err) : 0;
    if (!v || !f) {
        if (auto lg = noodle::log::get(noodle::log::Area::Space)) lg->error("shader {}: {}", name, err);
        if (v) glDeleteShader(v);
        return 0;
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glBindAttribLocation(p, A0, "a0");
    glBindAttribLocation(p, A1, "a1");
    glBindAttribLocation(p, A2, "a2");
    glBindAttribLocation(p, A3, "a3");
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        if (auto lg = noodle::log::get(noodle::log::Area::Space)) lg->error("link {}: {}", name, log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

// Upload `v` and point attributes at it: `sizes` floats per attribute, slots 0..n-1.
void stream(GLuint vbo, const std::vector<float>& v, std::initializer_list<int> sizes) {
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size() * sizeof(float)), v.data(), GL_STREAM_DRAW);
    int stride = 0;
    for (int s : sizes) stride += s;
    int off = 0;
    GLuint slot = 0;
    for (int s : sizes) {
        glEnableVertexAttribArray(slot);
        glVertexAttribPointer(slot, s, GL_FLOAT, GL_FALSE, stride * GLsizei(sizeof(float)),
                              reinterpret_cast<const void*>(std::intptr_t(off * sizeof(float))));
        off += s;
        ++slot;
    }
    for (; slot < 4; ++slot) glDisableVertexAttribArray(slot);
}

glm::vec3 g(const model::Vec3& v) { return {float(v.x), float(v.y), float(v.z)}; }

void uniforms(GLuint p, const glm::mat4& vp, const sp::Basis& b) {
    glUniformMatrix4fv(glGetUniformLocation(p, "uVP"), 1, GL_FALSE, glm::value_ptr(vp));
    const GLint r = glGetUniformLocation(p, "uRight"), u = glGetUniformLocation(p, "uUp");
    if (r >= 0) glUniform3f(r, float(b.right.x), float(b.right.y), float(b.right.z));
    if (u >= 0) glUniform3f(u, float(b.up.x), float(b.up.y), float(b.up.z));
}

}  // namespace

// ── M5: LOD + scope ─────────────────────────────────────────────────────────

double SpaceView::px_of(double world, const model::Vec3& at) const {
    const auto& c = cam();
    const auto b = sp::basis(c);
    const auto e = sp::eye(c);
    const double depth = (at.x - e.x) * b.forward.x + (at.y - e.y) * b.forward.y + (at.z - e.z) * b.forward.z;
    return sp::screen_px(world, depth, kFovY, view_h());
}

// Each container's members_shown for this frame, by its sphere's radius on
// screen. The scope (and what holds it) is always open: you are inside.
void SpaceView::update_lod() {
    m_members.clear();
    if (!m_scene) return;
    for (const auto& [id, k] : m_scene->blocks) {
        if (!k.container) continue;
        const bool open = id == m_scope || (!m_scope.empty() && m_map.within(m_scope, id));
        m_members[id] = open ? 1.0 : sp::members_shown(px_of(k.radius(), painted(id)));
    }
}

double SpaceView::visibility(const Uuid& id) const {
    double v = 1;
    const auto* i = m_map.idea(id);
    for (int guard = 0; i && !i->container.empty() && guard < 64; ++guard) {
        if (i->container == m_scope) break;
        if (auto it = m_members.find(i->container); it != m_members.end()) v *= it->second;
        i = m_map.idea(i->container);
    }
    return v;
}

// A ribbon end inside small containers slides toward each container's centre,
// innermost first, by how far it has faded: at banner-only it is the container.
model::Vec3 SpaceView::anchor(const Uuid& id) const {
    model::Vec3 p = drawn(id);
    const auto* i = m_map.idea(id);
    for (int guard = 0; i && !i->container.empty() && guard < 64; ++guard) {
        if (i->container == m_scope) break;
        auto it = m_members.find(i->container);
        if (it != m_members.end() && it->second < 1 && m_scene->blocks.contains(i->container))
            p = sp::lerp(drawn(i->container), p, it->second);
        i = m_map.idea(i->container);
    }
    return p;
}

double SpaceView::scope_fade(const Uuid& id) const {
    return sp::inside(m_map, id, m_scope) ? 1.0 : sp::kOutsideFade;
}

bool SpaceView::build_programs() {
    m_prog_bg     = program(m_es, kBgVs, kBgFs, "background");
    m_prog_bill   = program(m_es, kBillVs, kBillFs, "billboard");
    m_prog_ribbon = program(m_es, kRibbonVs, kRibbonFs, "ribbon");
    m_prog_ball   = program(m_es, kBallVs, kBallFs, "ball");
    m_prog_blur   = program(m_es, kBgVs, kBlurFs, "glow blur");   // M6: optional --
    m_prog_add    = program(m_es, kBgVs, kAddFs, "glow add");     // without them, no glow
    glGenVertexArrays(1, &m_vao);
    glGenBuffers(1, &m_vbo);
    return m_prog_bg && m_prog_bill && m_prog_ribbon && m_prog_ball;
}

void SpaceView::free_gl() {
    for (GLuint* p : {&m_prog_bg, &m_prog_bill, &m_prog_ribbon, &m_prog_ball, &m_prog_blur, &m_prog_add})
        if (*p) { glDeleteProgram(*p); *p = 0; }
    free_glow();
    if (m_vbo) { glDeleteBuffers(1, &m_vbo); m_vbo = 0; }
    if (m_vao) { glDeleteVertexArrays(1, &m_vao); m_vao = 0; }
}

bool SpaceView::on_render_gl(const Glib::RefPtr<Gdk::GLContext>&) {
    if (!m_gl_ok) {
        glClearColor(float(paint::kBg.r), float(paint::kBg.g), float(paint::kBg.b), 1);
        glClear(GL_COLOR_BUFFER_BIT);
        return true;
    }
    const auto& s = scene();
    const int mi = m_mode == Mode::Rings ? 1 : 0;
    if (m_need_fit[mi]) {
        m_need_fit[mi] = false;
        if (cam() == model::Camera{}) cam() = fitted();   // never looked at: frame it
    }
    // Faces of ideas that are gone.
    for (auto* cache : {&m_faces, &m_labels, &m_notes})
        for (auto it = cache->begin(); it != cache->end();) {
            if (s.blocks.contains(it->first)) { ++it; continue; }
            if (it->second.tex) glDeleteTextures(1, &it->second.tex);
            it = cache->erase(it);
        }

    // M6: the glow draws into its own target and comes back to GTK's.
    GLint screen_fb = 0, viewport[4] = {0, 0, 1, 1};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &screen_fb);
    glGetIntegerv(GL_VIEWPORT, viewport);

    if (m_rec) {
        // s013: a fly-through is being made: the next frame goes to the
        // encoder, and the view shows the video as it is made.
        record_frame();
        show_recording(screen_fb, viewport);
        m_camera_moved.emit();
        if (m_rec && !m_rec->finishing) queue_render();
        return true;
    }
    if (m_snap) take_snapshot(screen_fb, viewport);   // s012: offscreen first, then the frame as usual
    draw_scene(screen_fb, viewport);
    glBindVertexArray(m_vao);
    draw_hint();
    if (m_animate) ensure_tick();   // M6: drift + pulse
    // What was painted is where the next glide starts.
    m_shown.clear();
    for (const auto& [id, b] : s.blocks) m_shown[id] = painted(id);
    glBindVertexArray(0);
    m_camera_moved.emit();          // s009: the gizmo + readout follow the frame
    return true;
}

// The passes, bottom -> top, into `fb` (GTK's, or the snapshot's target).
void SpaceView::draw_scene(GLint fb, const GLint viewport[4]) {
    const auto& s = scene();
    m_glow_ribbons.clear();
    m_glow_balls.clear();

    glBindVertexArray(m_vao);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);   // premultiplied everywhere

    draw_background();
    if (!s.blocks.empty()) {
        update_lod();
        const glm::mat4 vp = view_proj();
        draw_containers(vp);
        draw_ribbons(vp);
        draw_blocks(vp);
        if (m_glow_on && m_glow > 0.0 && m_prog_blur && m_prog_add) draw_glow(vp, fb, viewport);
    }
}

// ── s012 (M8): the snapshot ─────────────────────────────────────────────────

void SpaceView::snapshot(const std::string& path, double scale,
                         std::function<void(bool, const std::string&)> done) {
    m_snap = Snap{path, std::clamp(scale, 0.5, 8.0), std::move(done)};
    queue_render();
}

// The same passes into a target of our own at `scale` x the view's size, read
// back, written as a PNG. Same aspect, same camera: the picture is the view.
void SpaceView::take_snapshot(GLint screen_fb, const GLint viewport[4]) {
    Snap snap = std::move(*m_snap);
    m_snap.reset();
    const auto finish = [snap](bool ok, std::string why) {
        // Out of the render callback before anything touches the UI.
        Glib::signal_idle().connect_once([snap, ok, why] { if (snap.done) snap.done(ok, why); });
    };
    GLint max_tex = 0, max_rb = 0, max_vp[2] = {0, 0};
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex);
    glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &max_rb);
    glGetIntegerv(GL_MAX_VIEWPORT_DIMS, max_vp);
    const int cap = std::max(256, std::min({kSnapMax, int(max_tex), int(max_rb), int(max_vp[0]), int(max_vp[1])}));
    // `scale` x the view's size in its own (logical) pixels: 2 on a HiDPI
    // screen is the screen's own sharpness.
    int w = int(std::lround(std::max(1, get_width()) * snap.scale));
    int h = int(std::lround(std::max(1, get_height()) * snap.scale));
    if (std::max(w, h) > cap) {
        const double f = double(cap) / std::max(w, h);
        w = std::max(1, int(w * f));
        h = std::max(1, int(h * f));
    }

    GLuint tex = 0, fbo = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;

    std::vector<unsigned char> px;
    if (complete) {
        const GLint vp[4] = {0, 0, w, h};
        glViewport(0, 0, w, h);
        glClearColor(float(paint::kBg.r), float(paint::kBg.g), float(paint::kBg.b), 1);
        glClear(GL_COLOR_BUFFER_BIT);
        draw_scene(GLint(fbo), vp);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        px.resize(std::size_t(w) * h * 4);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    }
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(screen_fb));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);
    if (!complete) {
        if (auto lg = log::get(log::Area::Space)) lg->warn("snapshot: {}x{} target incomplete", w, h);
        finish(false, "The graphics driver could not make a " + std::to_string(w) + " x " + std::to_string(h) + " picture.");
        return;
    }

    // GL rows run bottom up, RGBA; Cairo's ARGB32 is a native-endian word per
    // pixel, top down. Premultiplied in both (the passes blend that way).
    auto surf = Cairo::ImageSurface::create(Cairo::Surface::Format::ARGB32, w, h);
    surf->flush();
    unsigned char* dst = surf->get_data();
    const int stride = surf->get_stride();
    for (int y = 0; y < h; ++y) {
        const unsigned char* row = px.data() + std::size_t(h - 1 - y) * w * 4;
        auto* out = reinterpret_cast<std::uint32_t*>(dst + std::size_t(y) * stride);
        for (int x = 0; x < w; ++x) {
            const unsigned char* p = row + x * 4;
            out[x] = std::uint32_t(255) << 24 | std::uint32_t(p[0]) << 16 | std::uint32_t(p[1]) << 8 | p[2];
        }
    }
    surf->mark_dirty();
    try {
        surf->write_to_png(snap.path);
    } catch (const std::exception& e) {
        finish(false, std::string("Can't write ") + snap.path + ": " + e.what());
        return;
    }
    if (auto lg = log::get(log::Area::Space)) lg->info("snapshot {}x{} -> {}", w, h, snap.path);
    finish(true, {});
}

void SpaceView::draw_background() {
    glUseProgram(m_prog_bg);
    glUniform3f(glGetUniformLocation(m_prog_bg, "uBg"), float(paint::kBg.r), float(paint::kBg.g), float(paint::kBg.b));
    for (GLuint a = 0; a < 4; ++a) glDisableVertexAttribArray(a);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

void SpaceView::draw_containers(const glm::mat4& vp) {
    const auto& s = *m_scene;
    const auto& c = cam();
    const auto b = sp::basis(c);
    const auto eye = sp::eye(c);
    struct Item { Uuid id; model::Vec3 at; double depth; };
    std::vector<Item> items;
    for (const auto& [id, k] : s.blocks) {
        if (!k.container) continue;
        const auto at = drawn(id);
        const double depth = (at.x - eye.x) * b.forward.x + (at.y - eye.y) * b.forward.y + (at.z - eye.z) * b.forward.z;
        items.push_back({id, at, depth});
    }
    if (items.empty()) return;
    std::sort(items.begin(), items.end(), [](const Item& x, const Item& y) { return x.depth > y.depth; });

    std::vector<float> v;
    const float corners[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    for (const auto& it : items) {
        const auto* idea = m_map.idea(it.id);
        const auto col = paint::kind_colour(*idea);
        const bool sel = std::find(m_sel.begin(), m_sel.end(), it.id) != m_sel.end();
        // M5: the scope's own sphere is the wall around you -- faint; outside
        // the scope faint too; inside a small container, as visible as it is.
        const double world = it.id == m_scope ? 0.45 : scope_fade(it.id) * visibility(it.id);
        const float a = float(sp::fade(s.blocks.at(it.id).hop) * (sel ? 1.0 : (m_hover == it.id ? 0.85 : 0.6)) * world);
        if (a < 0.004f) continue;
        const float r = float(s.blocks.at(it.id).radius() * born(it.id));
        for (const auto& cn : corners)
            v.insert(v.end(), {float(it.at.x), float(it.at.y), float(it.at.z), cn[0], cn[1], r, 0.f,
                               float(sel ? paint::kAccent.r : col.r), float(sel ? paint::kAccent.g : col.g),
                               float(sel ? paint::kAccent.b : col.b), a});
        // M6 glow: a held or pointed-at container glows softly through.
        if ((sel || m_hover == it.id) && it.id != m_scope) {
            const auto gc = sel ? paint::kAccent : col;
            const float ga = a * (sel ? 0.30f : 0.18f);
            for (const auto& cn : corners)
                m_glow_balls.insert(m_glow_balls.end(), {float(it.at.x), float(it.at.y), float(it.at.z), cn[0], cn[1],
                                                         r * 1.05f, 0.f, float(gc.r), float(gc.g), float(gc.b), ga});
        }
    }
    glUseProgram(m_prog_ball);
    uniforms(m_prog_ball, vp, b);
    glUniform1f(glGetUniformLocation(m_prog_ball, "uSolid"), 0.f);
    stream(m_vbo, v, {3, 2, 2, 4});
    glDrawArrays(GL_TRIANGLES, 0, GLsizei(v.size() / 11));

    // Banners: each container's label, sitting on the top of its sphere.
    glUseProgram(m_prog_bill);
    uniforms(m_prog_bill, vp, b);
    glUniform1i(glGetUniformLocation(m_prog_bill, "uTex"), 0);
    glActiveTexture(GL_TEXTURE0);
    for (const auto& it : items) {
        if (it.id == m_scope) continue;   // the breadcrumb names where you are
        const double world = scope_fade(it.id) * visibility(it.id);
        if (world < 0.01) continue;
        const auto& f = face(*m_map.idea(it.id), true);
        const double r = s.blocks.at(it.id).radius() * born(it.id);
        const model::Vec3 at{it.at.x + b.up.x * r * 0.95, it.at.y + b.up.y * r * 0.95, it.at.z + b.up.z * r * 0.95};
        const float hw = float(f.w / 2), hh = float(f.h / 2);
        const float al = float(sp::fade(s.blocks.at(it.id).hop) * world);
        const bool held = m_hover == it.id || std::find(m_sel.begin(), m_sel.end(), it.id) != m_sel.end();
        const float bias = held ? 0.f : float(sp::dof_blur(it.depth, c.distance));   // M6: depth of field
        const float q[6][4] = {{-hw, -hh, 0, 1}, {hw, -hh, 1, 1}, {hw, hh, 1, 0}, {-hw, -hh, 0, 1}, {hw, hh, 1, 0}, {-hw, hh, 0, 0}};
        std::vector<float> lv;
        for (const auto& p : q) lv.insert(lv.end(), {float(at.x), float(at.y), float(at.z), p[0], p[1], p[2], p[3], al, bias});
        stream(m_vbo, lv, {3, 2, 2, 2});
        glBindTexture(GL_TEXTURE_2D, f.tex);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }
}

void SpaceView::draw_ribbons(const glm::mat4& vp) {
    const auto& s = *m_scene;
    if (s.ribbons.empty()) return;
    const auto eye = sp::eye(cam());
    const bool any_sel = !m_sel.empty();
    const double now = seconds();
    std::vector<float> v;
    for (const auto& r : s.ribbons) {
        const auto* ia = m_map.idea(r.a);
        const auto* ib = m_map.idea(r.b);
        if (!ia || !ib) continue;
        const auto ca = paint::kind_colour(*ia), cb = paint::kind_colour(*ib);
        // M6: four glow levels (ARCHITECTURE, R2.5), the select pulse on top.
        const bool sel_a = std::find(m_sel.begin(), m_sel.end(), r.a) != m_sel.end();
        const bool sel_b = std::find(m_sel.begin(), m_sel.end(), r.b) != m_sel.end();
        const bool hov = m_hover == r.a || m_hover == r.b;
        const sp::Glow level = sel_a || sel_b ? sp::Glow::Select
                             : hov            ? sp::Glow::Hover
                             : any_sel        ? sp::Glow::Dimmed
                                              : sp::Glow::Idle;
        const auto look = sp::thread_glow(level);
        const double fa = std::min(sp::fade(s.blocks.at(r.a).hop), sp::fade(s.blocks.at(r.b).hop));
        const double world = std::min(scope_fade(r.a), scope_fade(r.b));   // M5: faint if either end is outside
        const double base = fa * world;
        const float alpha = float(base * look.alpha);
        const double width = std::clamp(0.035 + 0.03 * r.weight, 0.035, 0.22) * look.width;
        const auto pa = anchor(r.a), pb = anchor(r.b);   // M5: pulled into small containers
        if (alpha < 0.004f || (pa == pb)) continue;
        const bool pulsing = level == sp::Glow::Select && m_animate;
        const int seg = pulsing ? 40 : 24;
        const auto pc = sp::lift(pa, pb);
        model::Vec3 prev_l, prev_r;
        glm::vec4 prev_c, prev_g;
        for (int k = 0; k <= seg; ++k) {
            const double t = double(k) / seg;
            const auto p = sp::on_curve(pa, pc, pb, t);
            const auto q = sp::on_curve(pa, pc, pb, std::min(1.0, t + 1e-3));
            const auto o = sp::on_curve(pa, pc, pb, std::max(0.0, t - 1e-3));
            const glm::vec3 tan = g(q) - g(o);
            glm::vec3 side = glm::cross(tan, g(eye) - g(p));
            const float sl = glm::length(side);
            side = sl > 1e-9f ? side / sl * float(width / 2) : glm::vec3(0);
            const model::Vec3 l{p.x - side.x, p.y - side.y, p.z - side.z}, rr{p.x + side.x, p.y + side.y, p.z + side.z};
            // The bead runs away from the selected end (both selected: from each).
            double bead = 0;
            if (pulsing) {
                if (sel_a) bead = std::max(bead, sp::pulse(t, now));
                if (sel_b) bead = std::max(bead, sp::pulse(1 - t, now));
            }
            const float wb = float(0.55 * bead);
            const glm::vec3 rgb(float(ca.r + (cb.r - ca.r) * t), float(ca.g + (cb.g - ca.g) * t), float(ca.b + (cb.b - ca.b) * t));
            const glm::vec3 lit = rgb + (glm::vec3(1) - rgb) * wb;
            const glm::vec4 c(lit, std::min(1.f, alpha + float(0.35 * bead)));
            const glm::vec4 gl(lit, float(std::min(1.0, base * look.halo * (1 + 1.5 * bead))));
            if (k > 0) {
                auto put = [&](std::vector<float>& out, const model::Vec3& x, const glm::vec4& cc, float across) {
                    out.insert(out.end(), {float(x.x), float(x.y), float(x.z), cc.r, cc.g, cc.b, cc.a, across, 0.f});
                };
                put(v, prev_l, prev_c, -1); put(v, prev_r, prev_c, 1); put(v, rr, c, 1);
                put(v, prev_l, prev_c, -1); put(v, rr, c, 1); put(v, l, c, -1);
                if (gl.a > 0.004f) {
                    put(m_glow_ribbons, prev_l, prev_g, -1); put(m_glow_ribbons, prev_r, prev_g, 1); put(m_glow_ribbons, rr, gl, 1);
                    put(m_glow_ribbons, prev_l, prev_g, -1); put(m_glow_ribbons, rr, gl, 1); put(m_glow_ribbons, l, gl, -1);
                }
            }
            prev_l = l; prev_r = rr; prev_c = c; prev_g = gl;
        }
    }
    if (v.empty()) return;
    glUseProgram(m_prog_ribbon);
    uniforms(m_prog_ribbon, vp, sp::basis(cam()));
    stream(m_vbo, v, {3, 4, 2});
    glDrawArrays(GL_TRIANGLES, 0, GLsizei(v.size() / 9));
}

void SpaceView::draw_blocks(const glm::mat4& vp) {
    const auto& s = *m_scene;
    const auto& c = cam();
    const auto b = sp::basis(c);
    const auto eye = sp::eye(c);
    const double vh = view_h();
    struct Item {
        const model::Idea* idea; model::Vec3 at; double depth; double alpha; sp::Lod lod;
        double grown, bias; bool sel, hov;   // M6
    };
    std::vector<Item> items;
    const bool any_sel = !m_sel.empty();
    for (const auto& id : s.order) {
        const auto& k = s.blocks.at(id);
        if (k.container) continue;
        const auto at = drawn(id);   // M6: the glide + the idle drift
        const double depth = (at.x - eye.x) * b.forward.x + (at.y - eye.y) * b.forward.y + (at.z - eye.z) * b.forward.z;
        if (depth <= 0.05) continue;   // behind the eye
        const double world = scope_fade(id) * visibility(id);   // M5: scope + small containers
        if (world < 0.004) continue;
        const bool sel = std::find(m_sel.begin(), m_sel.end(), id) != m_sel.end();
        const double depth_fade = std::clamp(1.3 - depth / (c.distance * 2.5), 0.55, 1.0);
        double a = sp::fade(k.hop) * depth_fade;
        if (any_sel && !sel && m_hover != id) a *= 0.7;
        if (sel || m_hover == id) a = 1;
        a *= world;
        const double grown = born(id);                                   // M6: blooming out of its parent
        a *= std::min(1.0, grown * 1.5);
        auto lod = sp::block_lod(sp::screen_px(k.h, depth, kFovY, vh));   // R3.6
        if (sel || m_hover == id) { lod.face = 1; lod.dot = 0; }        // what you point at is never a dot
        const double bias = sel || m_hover == id ? 0 : sp::dof_blur(depth, c.distance);   // M6: depth of field
        items.push_back({m_map.idea(id), at, depth, a, lod, grown, bias, sel, m_hover == id});
    }
    std::stable_sort(items.begin(), items.end(), [](const Item& x, const Item& y) { return x.depth > y.depth; });
    if (items.empty()) return;

    // Far: dots of the kind's colour (one draw, the ball program solid).
    {
        std::vector<float> v;
        const float corners[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
        for (const auto& it : items) {
            const float a = float(it.alpha * it.lod.dot);
            if (a < 0.004f) continue;
            const auto col = paint::kind_colour(*it.idea);
            const float r = float(3.5 * 2 * it.depth * std::tan(kFovY / 2) / vh);   // ~3.5 px whatever the depth
            for (const auto& cn : corners) {
                v.insert(v.end(), {float(it.at.x), float(it.at.y), float(it.at.z), cn[0], cn[1], r, 0.f,
                                   float(col.r), float(col.g), float(col.b), a});
                // M6 glow: far ideas twinkle a little.
                m_glow_balls.insert(m_glow_balls.end(), {float(it.at.x), float(it.at.y), float(it.at.z), cn[0], cn[1],
                                                         r * 2.4f, 0.f, float(col.r), float(col.g), float(col.b), a * 0.7f});
            }
        }
        if (!v.empty()) {
            glUseProgram(m_prog_ball);
            uniforms(m_prog_ball, vp, b);
            glUniform1f(glGetUniformLocation(m_prog_ball, "uSolid"), 1.f);
            stream(m_vbo, v, {3, 2, 2, 4});
            glDrawArrays(GL_TRIANGLES, 0, GLsizei(v.size() / 11));
        }
    }

    // Faces, far first; close ones with their notes card underneath (R3.6:
    // "full text close"). One buffer, one draw per quad (each has its texture).
    std::vector<GLuint> tex;
    std::vector<float> v;
    auto quad = [&v](const model::Vec3& at, double w, double h, double a, double bias) {
        const float hw = float(w / 2), hh = float(h / 2);
        const float q[6][4] = {{-hw, -hh, 0, 1}, {hw, -hh, 1, 1}, {hw, hh, 1, 0}, {-hw, -hh, 0, 1}, {hw, hh, 1, 0}, {-hw, hh, 0, 0}};
        for (const auto& p : q)
            v.insert(v.end(), {float(at.x), float(at.y), float(at.z), p[0], p[1], p[2], p[3], float(a), float(bias)});
    };
    const float corners[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    for (const auto& it : items) {
        const double a = it.alpha * it.lod.face;
        if (a < 0.004) continue;
        const Face& f = face(*it.idea, false);
        const double k = it.grown;
        // M6 glow: a soft aura in the idea's colour; brighter, and the accent, when held.
        {
            const auto col = it.sel ? paint::kAccent : paint::kind_colour(*it.idea);
            // Spread wide and kept low: added over the face, more washes its title out.
            const float ga = float(a * (it.sel ? 0.20 : it.hov ? 0.15 : 0.07));
            const float r = float(std::max(f.w, f.h) * 0.75 * k);
            for (const auto& cn : corners)
                m_glow_balls.insert(m_glow_balls.end(), {float(it.at.x), float(it.at.y), float(it.at.z), cn[0], cn[1], r, 0.f,
                                                         float(col.r), float(col.g), float(col.b), ga});
        }
        if (it.lod.notes > 0.004)
            if (const Face* n = notes_face(*it.idea)) {
                const double drop = (f.h / 2 + n->h / 2 - 0.04) * k;
                const model::Vec3 at{it.at.x - b.up.x * drop, it.at.y - b.up.y * drop, it.at.z - b.up.z * drop};
                quad(at, n->w * k, n->h * k, a * it.lod.notes, it.bias);
                tex.push_back(n->tex);
            }
        quad(it.at, f.w * k, f.h * k, a, it.bias);
        tex.push_back(f.tex);
    }
    if (v.empty()) return;
    glUseProgram(m_prog_bill);
    uniforms(m_prog_bill, vp, b);
    glUniform1i(glGetUniformLocation(m_prog_bill, "uTex"), 0);
    glActiveTexture(GL_TEXTURE0);
    stream(m_vbo, v, {3, 2, 2, 2});
    for (std::size_t k = 0; k < tex.size(); ++k) {
        glBindTexture(GL_TEXTURE_2D, tex[k]);
        glDrawArrays(GL_TRIANGLES, GLint(k * 6), 6);
    }
}

// ── M6: the glow (bloom) ────────────────────────────────────────────────────

// s010: the user's strength -- the add pass's gain; 0 skips the glow passes.
void SpaceView::set_glow(double strength) {
    strength = core::clamp_glow(strength);
    if (strength == m_glow) return;
    m_glow = strength;
    queue_render();
    m_glow_changed.emit();
}

bool SpaceView::glow_targets(int w, int h) {
    if (m_glow_ok && w == m_glow_w && h == m_glow_h) return true;
    free_glow();
    for (int k = 0; k < 2; ++k) {
        glGenTextures(1, &m_glow_tex[k]);
        glBindTexture(GL_TEXTURE_2D, m_glow_tex[k]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &m_glow_fbo[k]);
        glBindFramebuffer(GL_FRAMEBUFFER, m_glow_fbo[k]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_glow_tex[k], 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            if (auto lg = log::get(log::Area::Space)) lg->warn("glow target {}x{} incomplete: no glow", w, h);
            free_glow();
            m_glow_on = false;   // say it once, draw without it
            glBindTexture(GL_TEXTURE_2D, 0);
            return false;
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    m_glow_w = w;
    m_glow_h = h;
    m_glow_ok = true;
    if (auto lg = log::get(log::Area::Space)) lg->debug("glow targets {}x{}", w, h);
    return true;
}

void SpaceView::free_glow() {
    for (int k = 0; k < 2; ++k) {
        if (m_glow_fbo[k]) { glDeleteFramebuffers(1, &m_glow_fbo[k]); m_glow_fbo[k] = 0; }
        if (m_glow_tex[k]) { glDeleteTextures(1, &m_glow_tex[k]); m_glow_tex[k] = 0; }
    }
    m_glow_ok = false;
    m_glow_w = m_glow_h = 0;
}

void SpaceView::draw_glow(const glm::mat4& vp, GLint screen_fb, const GLint viewport[4]) {
    if (m_glow_ribbons.empty() && m_glow_balls.empty()) return;
    const int w = std::max(1, viewport[2] / 2), h = std::max(1, viewport[3] / 2);
    if (!glow_targets(w, h)) {
        glBindFramebuffer(GL_FRAMEBUFFER, GLuint(screen_fb));
        return;
    }
    // 1. What glows, half size.
    glBindFramebuffer(GL_FRAMEBUFFER, m_glow_fbo[0]);
    glViewport(0, 0, w, h);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    const auto b = sp::basis(cam());
    if (!m_glow_ribbons.empty()) {
        glUseProgram(m_prog_ribbon);
        uniforms(m_prog_ribbon, vp, b);
        stream(m_vbo, m_glow_ribbons, {3, 4, 2});
        glDrawArrays(GL_TRIANGLES, 0, GLsizei(m_glow_ribbons.size() / 9));
    }
    if (!m_glow_balls.empty()) {
        glUseProgram(m_prog_ball);
        uniforms(m_prog_ball, vp, b);
        glUniform1f(glGetUniformLocation(m_prog_ball, "uSolid"), 1.f);
        stream(m_vbo, m_glow_balls, {3, 2, 2, 4});
        glDrawArrays(GL_TRIANGLES, 0, GLsizei(m_glow_balls.size() / 11));
    }
    // 2. Blur: across, down, then again wider. Ends in target 0.
    glDisable(GL_BLEND);
    glUseProgram(m_prog_blur);
    glUniform1i(glGetUniformLocation(m_prog_blur, "uTex"), 0);
    glActiveTexture(GL_TEXTURE0);
    for (GLuint a = 0; a < 4; ++a) glDisableVertexAttribArray(a);
    const GLint step = glGetUniformLocation(m_prog_blur, "uStep");
    const float passes[4][3] = {{1, 0, 1.0f}, {0, 1, 1.0f}, {1, 0, 2.4f}, {0, 1, 2.4f}};
    for (int k = 0; k < 4; ++k) {
        glBindFramebuffer(GL_FRAMEBUFFER, m_glow_fbo[(k + 1) % 2]);
        glBindTexture(GL_TEXTURE_2D, m_glow_tex[k % 2]);
        glUniform2f(step, passes[k][0] * passes[k][2] / float(w), passes[k][1] * passes[k][2] / float(h));
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    // 3. Back to GTK's framebuffer: add it over the scene.
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(screen_fb));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glUseProgram(m_prog_add);
    glUniform1i(glGetUniformLocation(m_prog_add, "uTex"), 0);
    glUniform1f(glGetUniformLocation(m_prog_add, "uStrength"), float(m_glow));   // s010: the user's strength
    glBindTexture(GL_TEXTURE_2D, m_glow_tex[0]);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

// ── M6: the hint card, in Space ─────────────────────────────────────────────

model::canvas::Rect SpaceView::screen_box(const Uuid& id, const model::Vec3& at) const {
    const glm::vec4 c = view_proj() * glm::vec4(float(at.x), float(at.y), float(at.z), 1);
    const double W = std::max(get_width(), 1), H = std::max(get_height(), 1);
    if (c.w <= 1e-6f) return {W / 2, H / 2, 1, 1};   // behind the eye: the middle
    const double sx = (c.x / c.w * 0.5 + 0.5) * W, sy = (1 - (c.y / c.w * 0.5 + 0.5)) * H;
    double w = 1, h = 1;
    if (m_scene)
        if (auto it = m_scene->blocks.find(id); it != m_scene->blocks.end()) {
            if (it->second.container) {
                // A container is big: point at its top, where its banner is.
                const double r = px_of(it->second.radius(), at);
                return {sx - std::min(r, 90.0), sy - r, 2 * std::min(r, 90.0), std::min(2 * r, 30.0)};
            }
            w = px_of(it->second.w, at);
            h = px_of(it->second.h, at);
        }
    return {sx - w / 2, sy - h / 2, std::max(1.0, w), std::max(1.0, h)};
}

void SpaceView::draw_hint() {
    if (m_hint.empty() || m_drag != Drag::None || m_editor.editing() || !m_scene) return;
    const auto* i = m_map.idea(m_hint);
    if (!i || !m_scene->blocks.contains(m_hint)) { m_hint.clear(); return; }
    const Face* f = hint_face(*i);
    if (!f) return;
    const double W = std::max(get_width(), 1), H = std::max(get_height(), 1);
    const auto box = screen_box(m_hint, drawn(m_hint));
    const double m = kHintMargin;
    const auto card = model::canvas::card_spot(box, f->w - 2 * m, f->h - 2 * m, W, H);
    // Screen space, px, y down: the billboard program with an ortho matrix.
    const glm::mat4 ortho = glm::ortho(0.f, float(W), float(H), 0.f, -1.f, 1.f);
    const sp::Basis b{{0, 0, -1}, {1, 0, 0}, {0, -1, 0}};
    const float cx = float(card.x - m + f->w / 2), cy = float(card.y - m + f->h / 2);
    const float hw = float(f->w / 2), hh = float(f->h / 2);
    const float q[6][4] = {{-hw, -hh, 0, 1}, {hw, -hh, 1, 1}, {hw, hh, 1, 0}, {-hw, -hh, 0, 1}, {hw, hh, 1, 0}, {-hw, hh, 0, 0}};
    std::vector<float> v;
    for (const auto& p : q) v.insert(v.end(), {cx, cy, 0.f, p[0], p[1], p[2], p[3], 1.f, 0.f});
    glUseProgram(m_prog_bill);
    uniforms(m_prog_bill, ortho, b);
    glUniform1i(glGetUniformLocation(m_prog_bill, "uTex"), 0);
    glActiveTexture(GL_TEXTURE0);
    stream(m_vbo, v, {3, 2, 2, 2});
    glBindTexture(GL_TEXTURE_2D, f->tex);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

}  // namespace noodle
