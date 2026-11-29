#include "SpaceView.hpp"
#include "BlockPaint.hpp"
#include "Log.hpp"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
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
// One VAO, one stream VBO; each pass uploads its vertices and draws.
// Bloom and depth of field are the M6 wow pass (ARCHITECTURE), not here.

namespace noodle {

namespace sp = model::space;
using model::Uuid;

namespace {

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

// Billboard: a0 centre, a1 corner (world units along right / up), a2 uv, a3 alpha.
const char* kBillVs = R"(
in vec3 a0; in vec2 a1; in vec2 a2; in float a3;
uniform mat4 uVP; uniform vec3 uRight; uniform vec3 uUp;
out vec2 vUv; out float vAlpha;
void main() {
    vec3 p = a0 + uRight * a1.x + uUp * a1.y;
    vUv = a2; vAlpha = a3;
    gl_Position = uVP * vec4(p, 1.0);
})";
const char* kBillFs = R"(
in vec2 vUv; in float vAlpha;
out vec4 frag;
uniform sampler2D uTex;
void main() { frag = texture(uTex, vUv) * vAlpha; })";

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
void main() {
    vC = a1; vCol = a3;
    gl_Position = uVP * vec4(a0 + (uRight * a1.x + uUp * a1.y) * a2.x, 1.0);
})";
const char* kBallFs = R"(
in vec2 vC; in vec4 vCol;
out vec4 frag;
void main() {
    float r2 = dot(vC, vC);
    if (r2 > 1.0) discard;
    float rim = pow(r2, 3.0);
    float a = vCol.a * (0.10 + 0.55 * rim) * (1.0 - smoothstep(0.94, 1.0, r2));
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

bool SpaceView::build_programs() {
    m_prog_bg     = program(m_es, kBgVs, kBgFs, "background");
    m_prog_bill   = program(m_es, kBillVs, kBillFs, "billboard");
    m_prog_ribbon = program(m_es, kRibbonVs, kRibbonFs, "ribbon");
    m_prog_ball   = program(m_es, kBallVs, kBallFs, "ball");
    glGenVertexArrays(1, &m_vao);
    glGenBuffers(1, &m_vbo);
    return m_prog_bg && m_prog_bill && m_prog_ribbon && m_prog_ball;
}

void SpaceView::free_gl() {
    for (GLuint* p : {&m_prog_bg, &m_prog_bill, &m_prog_ribbon, &m_prog_ball})
        if (*p) { glDeleteProgram(*p); *p = 0; }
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
    for (auto* cache : {&m_faces, &m_labels})
        for (auto it = cache->begin(); it != cache->end();) {
            if (s.blocks.contains(it->first)) { ++it; continue; }
            if (it->second.tex) glDeleteTextures(1, &it->second.tex);
            it = cache->erase(it);
        }

    glBindVertexArray(m_vao);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);   // premultiplied everywhere

    draw_background();
    if (!s.blocks.empty()) {
        const glm::mat4 vp = view_proj();
        draw_containers(vp);
        draw_ribbons(vp);
        draw_blocks(vp);
    }
    // What was painted is where the next glide starts.
    m_shown.clear();
    for (const auto& [id, b] : s.blocks) m_shown[id] = painted(id);
    glBindVertexArray(0);
    return true;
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
        const auto at = painted(id);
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
        const float a = float(sp::fade(s.blocks.at(it.id).hop) * (sel ? 1.0 : (m_hover == it.id ? 0.85 : 0.6)));
        const float r = float(s.blocks.at(it.id).radius());
        for (const auto& cn : corners)
            v.insert(v.end(), {float(it.at.x), float(it.at.y), float(it.at.z), cn[0], cn[1], r, 0.f,
                               float(sel ? paint::kAccent.r : col.r), float(sel ? paint::kAccent.g : col.g),
                               float(sel ? paint::kAccent.b : col.b), a});
    }
    glUseProgram(m_prog_ball);
    uniforms(m_prog_ball, vp, b);
    stream(m_vbo, v, {3, 2, 2, 4});
    glDrawArrays(GL_TRIANGLES, 0, GLsizei(v.size() / 11));

    // Banners: each container's label, sitting on the top of its sphere.
    glUseProgram(m_prog_bill);
    uniforms(m_prog_bill, vp, b);
    glUniform1i(glGetUniformLocation(m_prog_bill, "uTex"), 0);
    glActiveTexture(GL_TEXTURE0);
    for (const auto& it : items) {
        const auto& f = face(*m_map.idea(it.id), true);
        const double r = s.blocks.at(it.id).radius();
        const model::Vec3 at{it.at.x + b.up.x * r * 0.95, it.at.y + b.up.y * r * 0.95, it.at.z + b.up.z * r * 0.95};
        const float hw = float(f.w / 2), hh = float(f.h / 2);
        const float al = float(sp::fade(s.blocks.at(it.id).hop));
        const float q[6][4] = {{-hw, -hh, 0, 1}, {hw, -hh, 1, 1}, {hw, hh, 1, 0}, {-hw, -hh, 0, 1}, {hw, hh, 1, 0}, {-hw, hh, 0, 0}};
        std::vector<float> lv;
        for (const auto& p : q) lv.insert(lv.end(), {float(at.x), float(at.y), float(at.z), p[0], p[1], p[2], p[3], al});
        stream(m_vbo, lv, {3, 2, 2, 1});
        glBindTexture(GL_TEXTURE_2D, f.tex);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }
}

void SpaceView::draw_ribbons(const glm::mat4& vp) {
    const auto& s = *m_scene;
    if (s.ribbons.empty()) return;
    const auto eye = sp::eye(cam());
    const bool any_sel = !m_sel.empty();
    constexpr int kSeg = 24;
    std::vector<float> v;
    for (const auto& r : s.ribbons) {
        const auto* ia = m_map.idea(r.a);
        const auto* ib = m_map.idea(r.b);
        if (!ia || !ib) continue;
        const auto ca = paint::kind_colour(*ia), cb = paint::kind_colour(*ib);
        const bool lit = std::find(m_sel.begin(), m_sel.end(), r.a) != m_sel.end() ||
                         std::find(m_sel.begin(), m_sel.end(), r.b) != m_sel.end() ||
                         m_hover == r.a || m_hover == r.b;
        const double fa = std::min(sp::fade(s.blocks.at(r.a).hop), sp::fade(s.blocks.at(r.b).hop));
        const float alpha = float(fa * (lit ? 0.95 : (any_sel ? 0.22 : 0.55)));
        const double width = std::clamp(0.035 + 0.03 * r.weight, 0.035, 0.22) * (lit ? 1.6 : 1.0);
        const auto pa = painted(r.a), pb = painted(r.b);
        const auto pc = sp::lift(pa, pb);
        model::Vec3 prev_l, prev_r;
        glm::vec4 prev_c;
        for (int k = 0; k <= kSeg; ++k) {
            const double t = double(k) / kSeg;
            const auto p = sp::on_curve(pa, pc, pb, t);
            const auto q = sp::on_curve(pa, pc, pb, std::min(1.0, t + 1e-3));
            const auto o = sp::on_curve(pa, pc, pb, std::max(0.0, t - 1e-3));
            const glm::vec3 tan = g(q) - g(o);
            glm::vec3 side = glm::cross(tan, g(eye) - g(p));
            const float sl = glm::length(side);
            side = sl > 1e-9f ? side / sl * float(width / 2) : glm::vec3(0);
            const model::Vec3 l{p.x - side.x, p.y - side.y, p.z - side.z}, rr{p.x + side.x, p.y + side.y, p.z + side.z};
            const glm::vec4 c(float(ca.r + (cb.r - ca.r) * t), float(ca.g + (cb.g - ca.g) * t),
                              float(ca.b + (cb.b - ca.b) * t), alpha);
            if (k > 0) {
                auto put = [&](const model::Vec3& x, const glm::vec4& cc, float across) {
                    v.insert(v.end(), {float(x.x), float(x.y), float(x.z), cc.r, cc.g, cc.b, cc.a, across, 0.f});
                };
                put(prev_l, prev_c, -1); put(prev_r, prev_c, 1); put(rr, c, 1);
                put(prev_l, prev_c, -1); put(rr, c, 1); put(l, c, -1);
            }
            prev_l = l; prev_r = rr; prev_c = c;
        }
    }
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
    struct Item { const model::Idea* idea; model::Vec3 at; double depth; int hop; };
    std::vector<Item> items;
    for (const auto& id : s.order) {
        const auto& k = s.blocks.at(id);
        if (k.container) continue;
        const auto at = painted(id);
        const double depth = (at.x - eye.x) * b.forward.x + (at.y - eye.y) * b.forward.y + (at.z - eye.z) * b.forward.z;
        if (depth <= 0.05) continue;   // behind the eye
        items.push_back({m_map.idea(id), at, depth, k.hop});
    }
    std::stable_sort(items.begin(), items.end(), [](const Item& x, const Item& y) { return x.depth > y.depth; });

    // One buffer for every quad; one draw per quad (each has its own texture).
    std::vector<const Face*> faces;
    std::vector<float> v;
    const bool any_sel = !m_sel.empty();
    for (const auto& it : items) {
        const Face& f = face(*it.idea, false);
        faces.push_back(&f);
        const bool sel = std::find(m_sel.begin(), m_sel.end(), it.idea->id) != m_sel.end();
        const double depth_fade = std::clamp(1.3 - it.depth / (c.distance * 2.5), 0.55, 1.0);
        double a = sp::fade(it.hop) * depth_fade;
        if (any_sel && !sel && m_hover != it.idea->id) a *= 0.7;
        if (sel || m_hover == it.idea->id) a = 1;
        const float hw = float(f.w / 2), hh = float(f.h / 2);
        const float q[6][4] = {{-hw, -hh, 0, 1}, {hw, -hh, 1, 1}, {hw, hh, 1, 0}, {-hw, -hh, 0, 1}, {hw, hh, 1, 0}, {-hw, hh, 0, 0}};
        for (const auto& p : q)
            v.insert(v.end(), {float(it.at.x), float(it.at.y), float(it.at.z), p[0], p[1], p[2], p[3], float(a)});
    }
    if (v.empty()) return;
    glUseProgram(m_prog_bill);
    uniforms(m_prog_bill, vp, b);
    glUniform1i(glGetUniformLocation(m_prog_bill, "uTex"), 0);
    glActiveTexture(GL_TEXTURE0);
    stream(m_vbo, v, {3, 2, 2, 1});
    for (std::size_t k = 0; k < faces.size(); ++k) {
        glBindTexture(GL_TEXTURE_2D, faces[k]->tex);
        glDrawArrays(GL_TRIANGLES, GLint(k * 6), 6);
    }
}

}  // namespace noodle
