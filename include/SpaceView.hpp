#pragma once
// SpaceView -- the 3D view (M4, s006): a Gtk::GLArea drawing the map in
// Sphere or Rings mode around its focus (R4), OpenGL 3.3 core / GLES 3.0.
//
// Split class (RULES placement table); this header is the index.
//   SpaceView.cpp         -- lifecycle: realize / unrealize, the scene (model::space),
//                            the glide, mode, focus, selection, the Shell's side
//   SpaceView_render.cpp  -- on_render: shaders, the passes (background,
//                            container spheres, thread ribbons, billboards)
//   SpaceView_input.cpp   -- pointer (orbit, pan, dolly, click, double-click),
//                            keys, picking (a ray into model::space::pick)
//   SpaceView_camera.cpp  -- the orbit camera: matrices, orbit / dolly / pan,
//                            fit, the camera tween
//   SpaceView_text.cpp    -- Pango -> texture cache: each idea's face painted
//                            with paint::block, uploaded once, redone on change
//
// The rules it keeps:
//   * A thin projection (RULES): where things are is model::space (GTK-free,
//     selftested) -- this class measures text, uploads it, and draws.
//   * Nothing here is a step. The camera lives in the map's "sphere" / "rings"
//     ViewState (saved, never undone, R9.1); the focus is the map's
//     (navigation, R4.5); selection and mode are not saved.
//   * Every move glides: a new focus (the wormhole), Sphere <-> Rings, an edit
//     made on the canvas -- blocks travel from where they were painted.
//   * M5 (s007): containers in space. Double-click a container and the camera
//     flies inside: its members become the world, the rest stays faint around
//     you (R3.5); Backspace / Esc / scrolling out climb back, the breadcrumb
//     jumps. The scope is navigation: not saved, not a step, and while inside
//     the camera is a session one (m_scope_cam) so the map's saved camera stays
//     the whole-map view. LOD by size on screen (R3.6): dot / face / face +
//     notes; a small container shows its banner only (model::space::block_lod,
//     members_shown). Delete works here too (one verb, one step).
#include "model/Map.hpp"
#include "model/SpaceGeom.hpp"

#include <epoxy/gl.h>
#include <glm/mat4x4.hpp>
#include <gtkmm/glarea.h>
#include <sigc++/signal.h>

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Gtk { class GestureDrag; }

namespace noodle {

class SpaceView : public Gtk::GLArea {
public:
    SpaceView(model::Map& map, model::MapJournal& journal);
    ~SpaceView() override;

    // ── the Shell's side ────────────────────────────────────────────────────
    void map_changed();                                  // category: lifecycle: a write happened -> re-arrange (glides)
    void map_replaced();                                 // category: lifecycle: New / Open -> forget, fit on next show
    std::vector<std::string> selection_keys() const;     // category: selection: "i:<uuid>" (the journal's form)
    void apply_keys(const std::vector<std::string>& k);  // category: selection: undo / redo / a view switch hand back
    sigc::signal<void()>& signal_focus_changed() { return m_focus_changed; }   // the canvas re-forms too
    sigc::signal<void()>& signal_mode_changed()  { return m_mode_changed; }

    using Mode = model::space::Mode;
    void set_mode(Mode m);                               // category: lifecycle: Sphere <-> Rings (glides)
    Mode mode() const { return m_mode; }
    void refocus(const model::Uuid& id);                 // category: lifecycle: the wormhole (R4.5)
    void focus_selected();                               // category: lifecycle: Enter / the toolbar
    void fit();                                          // category: camera: the whole map (or scope) in view (Home)
    void zoom_step(double factor);                       // category: camera: dolly toward / away (+ / -)

    // ── M5: containers in space ─────────────────────────────────────────────
    const model::Uuid& scope() const { return m_scope; } // "" = the whole map
    std::vector<model::Uuid> scope_path() const;         // category: scope: the breadcrumb, outermost first
    void enter(const model::Uuid& container);            // category: scope: fly inside (double-click a sphere)
    void leave();                                        // category: scope: up one level (Backspace / Esc)
    void leave_to(const model::Uuid& scope);             // category: scope: the breadcrumb ("" = the whole map)
    sigc::signal<void()>& signal_scope_changed() { return m_scope_changed; }
    void delete_selection();                             // category: selection: Delete -- one step

private:
    // ── SpaceView.cpp ───────────────────────────────────────────────────────
    void on_gl_realize();                                // category: lifecycle
    void on_gl_unrealize();                              // category: lifecycle
    const model::space::Scene& scene();                  // category: lifecycle: arranged on demand, cached until a write
    model::Vec3 painted(const model::Uuid& id) const;    // category: lifecycle: mid-glide: between
    void ensure_tick();                                  // category: lifecycle: frame clock while anything moves
    bool on_tick(const Glib::RefPtr<Gdk::FrameClock>& clock);
    model::space::Size measure(const model::Idea& i);    // category: lifecycle: the SizeFn (world units)
    void select(std::vector<model::Uuid> ids);           // category: selection
    void set_scope(const model::Uuid& to, double ms);    // category: scope: switch + fly (enter / leave share it)
    void follow_scope();                                 // category: scope: after a re-arrange, keep up with the container

    // ── SpaceView_render.cpp: LOD (R3.6) ────────────────────────────────────
    void update_lod();                                   // category: render: each container's members_shown, this frame
    double visibility(const model::Uuid& id) const;      // category: render: product over its containers below the scope
    model::Vec3 anchor(const model::Uuid& id) const;     // category: render: where a ribbon end goes (pulled into small containers)
    double scope_fade(const model::Uuid& id) const;      // category: render: 1 inside the scope, faint outside
    double px_of(double world, const model::Vec3& at) const;   // category: render: height on screen

    // ── SpaceView_render.cpp ────────────────────────────────────────────────
    bool on_render_gl(const Glib::RefPtr<Gdk::GLContext>& ctx);   // category: render
    bool build_programs();                               // category: render: compile + link, or say why not
    void free_gl();                                      // category: render
    void draw_background();                              // category: render
    void draw_containers(const glm::mat4& vp);           // category: render
    void draw_ribbons(const glm::mat4& vp);              // category: render
    void draw_blocks(const glm::mat4& vp);               // category: render: dots far, faces, notes cards close (M5)

    // ── SpaceView_input.cpp ─────────────────────────────────────────────────
    void build_input();                                  // category: input
    void on_drag_begin(double x, double y);              // category: input: left = orbit, middle / right = pan
    void on_drag_update(double dx, double dy);
    void on_drag_end(double dx, double dy);
    void on_double(int n, double x, double y);           // category: input: double-click -> refocus
    void on_motion(double x, double y);                  // category: input: hover
    bool on_scroll(double dx, double dy);                // category: input: dolly
    bool on_key(guint keyval, guint code, Gdk::ModifierType state);
    model::Uuid pick_at(double x, double y);             // category: input: screen -> ray -> model::space::pick

    // ── SpaceView_camera.cpp ────────────────────────────────────────────────
    model::Camera& cam();                                // category: camera: this mode's (in the map); inside a scope, the session's
    const model::Camera& cam() const;
    static model::Camera default_camera(Mode m);         // category: camera: a slight turn, so it reads as 3D
    double aspect() const;                               // category: camera
    glm::mat4 view_proj() const;                         // category: camera
    void orbit(double dyaw, double dpitch);              // category: camera
    void dolly(double factor);                           // category: camera
    void pan(double dx_px, double dy_px);                // category: camera
    model::Camera fitted() const;                        // category: camera: target the focus (or the scope), back far enough
    void tween_camera(const model::Camera& to, double ms);   // category: camera
    void stop_tween();                                   // category: camera: a hand on the camera wins

    // ── SpaceView_text.cpp ──────────────────────────────────────────────────
    struct Face {
        GLuint      tex = 0;
        std::string key;              // what it was painted from: redo when this changes
        double      w = 1, h = 1;     // the quad, world units (the halo margin included)
    };
    const Face& face(const model::Idea& i, bool label_only);   // category: text: paint + upload when stale
    const Face* notes_face(const model::Idea& i);        // category: text: M5 LOD -- the notes card (nullptr: no notes)
    std::string face_key(const model::Idea& i) const;   // category: text
    void drop_faces();                                   // category: text: (GL current) delete every texture

    model::Map&        m_map;
    model::MapJournal& m_journal;
    Mode               m_mode = Mode::Sphere;

    // Scene + the glide (paint only; picking uses the final scene).
    std::optional<model::space::Scene> m_scene;
    std::map<model::Uuid, model::Vec3> m_shown;   // last painted positions
    std::map<model::Uuid, model::Vec3> m_from;    // where each moving block started
    bool     m_glide_next = true;                 // the next arrange glides (false: appear in place)
    double   m_glide_ms = 600;
    gint64   m_glide_t0 = 0;
    guint    m_tick = 0;
    std::map<std::string, model::space::Size> m_sizes;   // "<shape>|<kind>|<title>" -> world size

    // Camera tween.
    bool          m_tween = false;
    model::Camera m_cam_from, m_cam_to;
    gint64        m_tween_t0 = 0;
    double        m_tween_ms = 450;
    bool          m_need_fit[2] = {true, true};   // Sphere, Rings: fit at the next render if the camera is default

    // Selection + hover (not saved, not steps).
    std::vector<model::Uuid> m_sel;
    model::Uuid              m_hover;

    // The pointer gesture in flight.
    enum class Drag { None, Orbit, Pan };
    Drag   m_drag = Drag::None;
    bool   m_moved = false;
    double m_x0 = 0, m_y0 = 0, m_lx = 0, m_ly = 0;   // press + last offset, px
    bool   m_press_toggle = false;
    Glib::RefPtr<Gtk::GestureDrag> m_drag_gesture;

    // GL. All of it is made in realize and freed in unrealize.
    bool        m_gl_ok = false;
    bool        m_es = false;          // a GLES context (shader header differs)
    GLuint      m_vao = 0, m_vbo = 0;
    GLuint      m_prog_bg = 0, m_prog_bill = 0, m_prog_ribbon = 0, m_prog_ball = 0;
    std::map<model::Uuid, Face> m_faces;
    std::map<model::Uuid, Face> m_labels;   // containers' banners
    std::map<model::Uuid, Face> m_notes;    // M5: notes cards (LOD close)

    // M5: the scope (navigation: not saved, not a step).
    model::Uuid                    m_scope;
    model::Camera                  m_scope_cam;      // the camera while inside
    std::optional<model::Vec3>     m_scope_at;       // the scope's centre when last arranged
    std::map<model::Uuid, double>  m_members;        // container -> members_shown, this frame

    sigc::signal<void()> m_focus_changed, m_mode_changed, m_scope_changed;
};

}  // namespace noodle
