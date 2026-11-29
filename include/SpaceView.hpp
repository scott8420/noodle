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
//   SpaceView_record.cpp  -- s013 (M9): the fly-through -- the tour's frames
//                            rendered offscreen, piped to ffmpeg (core::Recorder)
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
//   * M6 (s008): the wow pass. A glow layer (ribbons, dots, rims, an aura
//     round each idea) drawn at half size, blurred, added over the scene --
//     the bloom; depth of field as a texture LOD bias by distance from the
//     focused depth; thread glow levels and the select pulse; a gentle idle
//     drift; every glide travels around the focus and settles (orbit_path,
//     settle); new ideas bloom out of their parent; Tidy here is the settle.
//     Editing comes to Space: Tab / N / F2 and the shared IdeaEditor, and the
//     hint card (paint::hint_card as a texture). The numbers are all
//     model::space (SpaceWow.hpp, selftested).
//   * s009: navigation (Scott's asks). An ANCHOR is the idea the camera
//     orbits: anchor_on() flies the target to it (A / the toolbar, a jump, a
//     hop) and the camera keeps following it when the map re-forms. Arrows
//     hop to the nearest idea that way on screen (Shift+arrows orbit). FLY
//     (F) frees the camera: W A S D / Q E move, a drag or the arrows turn your
//     head where you stand. A jump (Ctrl+F, /, J) finds an idea by name and
//     flies there -- into its container if it has one. The axis gizmo snaps
//     the view (snap_to_axis). All navigation: not saved, not a step. The
//     numbers are model::space (SpaceNav.hpp, selftested); SpaceNav is the
//     gizmo + readout + hop pad, SpaceJump the find popover.
#include "IdeaEditor.hpp"
#include "SpaceJump.hpp"
#include "core/Recorder.hpp"
#include "model/CanvasGeom.hpp"
#include "model/Map.hpp"
#include "model/SpaceGeom.hpp"
#include "model/SpaceNav.hpp"
#include "model/SpaceTour.hpp"

#include <epoxy/gl.h>
#include <glm/mat4x4.hpp>
#include <gtkmm/glarea.h>
#include <sigc++/signal.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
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

    // ── M6: editing in Space + the settle ───────────────────────────────────
    void add_linked();                                   // category: edit: Tab -- a new idea off the selection (one step)
    void add_free();                                     // category: edit: N -- a new idea in the scope (one step)
    void edit_selection();                               // category: edit: F2 -- the shared IdeaEditor
    void tidy();                                         // category: lifecycle: nothing to forget in 3D: every block settles into orbit (not a step)

    // ── s009: navigation ────────────────────────────────────────────────────
    model::space::Basis camera_basis() const;            // category: camera: for the gizmo
    void snap_to_axis(int axis, int sign);               // category: camera: the gizmo -- look along an axis
    void anchor_on(const model::Uuid& id);               // category: camera: fly to it and orbit it; selects it
    void anchor_selected();                              // category: camera: A / the toolbar
    const model::Uuid& anchor() const { return m_anchor; }
    void hop(double dx, double dy);                      // category: camera: arrows / the pad -- the nearest idea that way
    void open_jump();                                    // category: camera: Ctrl+F, /, J -- find an idea by name
    void jump_to(const model::Uuid& id);                 // category: camera: into its container if need be, then anchor
    void set_flying(bool on);                            // category: camera: F -- move freely, look around
    bool flying() const { return m_flying; }

    // ── s012 (M8): the snapshot ─────────────────────────────────────────────
    // A PNG of the view as it stands, rendered offscreen at `scale` x the
    // view's pixel size (capped at kSnapMax a side) on the next frame -- no hint
    // card, no hover. `done(ok, error)` runs from the main loop afterwards.
    void snapshot(const std::string& path, double scale,
                  std::function<void(bool, const std::string&)> done);   // category: render
    static constexpr int kSnapMax = 8192;

    // ── s013 (M9): the fly-through ──────────────────────────────────────────
    // A WebM of the tour (model::space::tour): the overview, the focus and the
    // ideas nearest it, back out and round. Frames are rendered offscreen at
    // the video's size, one per GTK frame, and piped to ffmpeg; the view shows
    // them as they go (letterboxed). The camera, scope and selection are put
    // back afterwards: a recording changes nothing. Returns "" if it started,
    // else why not (no ffmpeg, no WebM encoder, no 3D). `done(ok, why)` runs
    // from the main loop at the end; why = "" when cancelled.
    struct VideoOptions { int width = 1920, height = 1080, fps = model::space::kTourFps; };
    std::string record(const std::string& path, const VideoOptions& o,
                       std::function<void(bool, const std::string&)> done);   // category: record
    void cancel_recording();                             // category: record: stop, delete the part-made file
    bool recording() const { return bool(m_rec); }
    double record_progress() const;                      // category: record: 0..1 (frames made; then encoding)
    std::string record_status() const;                   // category: record: "Frame 120 of 870" / "Finishing the video..."
    // s010: how strongly ideas, threads and dots glow (the bloom's gain):
    // 0 = off, 1 = the s008 look, 2 = strongest (core::Prefs clamps). Saved by
    // the Shell; NOODLE_GLOW=0 still forces the bloom off whatever this says.
    void set_glow(double strength);                      // category: render
    double glow() const { return m_glow; }
    sigc::signal<void()>& signal_glow_changed() { return m_glow_changed; }
    struct NavState {
        model::Uuid        anchor_id;      // what the camera orbits ("" = a point in space)
        std::string        anchor_title;
        bool               anchored = false;   // an idea the user anchored on (vs the focus by default)
        bool               anchor_container = false;
        bool               flying = false;
        model::space::Where where;
        std::string        inside_title;   // the innermost container the eye is in
        std::string        scope_title;    // the container navigated into (the breadcrumb's last), "" = top
    };
    NavState nav_state();                                // category: camera: the readout
    sigc::signal<void()>& signal_camera_moved() { return m_camera_moved; }   // every frame drawn
    sigc::signal<void()>& signal_nav_changed()  { return m_nav_changed; }    // anchor / fly switched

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
    model::Vec3 glide_centre() const;                    // category: lifecycle: what glides orbit (the focus, or the scope)
    double glide_t() const;                              // category: lifecycle: 0..1 through the glide (raw)
    double born(const model::Uuid& id) const;            // category: lifecycle: M6 bloom-in size (1 = grown)
    model::Vec3 drawn(const model::Uuid& id) const;      // category: lifecycle: painted + the idle drift (paint only)
    double seconds() const;                              // category: lifecycle: since the view was made (drift, pulse)
    void after_add(const model::Uuid& id);               // category: edit: select it, open the editor where it lands
    void size_allocate_vfunc(int w, int h, int baseline) override;   // category: lifecycle: the editor popover follows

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
    // M6: the glow (bloom) -- what glows is collected while the scene draws,
    // then drawn half size, blurred, and added over the scene.
    bool glow_targets(int w, int h);                     // category: render: (re)make the two half-size targets
    void free_glow();                                    // category: render
    void draw_glow(const glm::mat4& vp, GLint screen_fb, const GLint viewport[4]);   // category: render
    void draw_hint();                                    // category: render: the hint card, screen space, last
    // s012: the passes, into any target (GTK's, or the snapshot's).
    void draw_scene(GLint fb, const GLint viewport[4]);  // category: render
    void take_snapshot(GLint screen_fb, const GLint viewport[4]);   // category: render: offscreen, read back, PNG
    model::canvas::Rect screen_box(const model::Uuid& id, const model::Vec3& at) const;   // category: render: an idea's box on screen, px
    // s013: the size the passes draw for -- the video's while recording, else the widget's.
    int view_w() const;                                  // category: render
    int view_h() const;                                  // category: render

    // ── SpaceView_record.cpp ────────────────────────────────────────────────
    bool record_frame();                                 // category: record: one tour frame -> the encoder (false: none this time)
    void show_recording(GLint screen_fb, const GLint viewport[4]);   // category: record: the last frame, letterboxed, as the view
    void end_recording(bool ok, const std::string& why); // category: record: put everything back, say how it went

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
    bool pickable(const model::Uuid& id) const;          // category: input: inside the scope, shown, not the scope
    std::vector<model::space::OnScreen> on_screen();     // category: input: s009 -- what hop() chooses from
    void on_key_up(guint keyval, guint code, Gdk::ModifierType state);   // category: input: fly keys let go
    bool fly_key(guint keyval, bool down);               // category: input: W A S D Q E Shift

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
    void set_anchor(const model::Uuid& id);              // category: camera: s009 ("" = none); says so
    void follow_anchor();                                // category: camera: after a re-arrange, keep orbiting it
    void look_around(double dyaw, double dpitch);        // category: camera: fly -- the eye stays
    bool fly_tick(double dt);                            // category: camera: held keys move the eye; true = moving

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
    const Face* hint_face(const model::Idea& i);         // category: text: M6 -- the hint card (paint::hint_card)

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

    // M6: the wow pass.
    std::set<model::Uuid> m_born;                    // blooming out of their parent this glide
    gint64                m_t0 = 0;                  // the view's birth: drift + pulse clock
    bool                  m_animate = true;          // gtk-enable-animations: drift + pulse
    bool                  m_glow_on = true;          // NOODLE_GLOW=0 turns the bloom off
    double                m_glow = 1.0;              // s010: the user's glow strength (0..2)
    bool                  m_glow_ok = false;         // the targets are complete
    GLuint                m_glow_fbo[2] = {0, 0}, m_glow_tex[2] = {0, 0};
    int                   m_glow_w = 0, m_glow_h = 0;
    GLuint                m_prog_blur = 0, m_prog_add = 0;
    std::vector<float>    m_glow_ribbons;            // ribbon vertices (the ribbon layout), halo alpha
    std::vector<float>    m_glow_balls;              // ball vertices (the ball layout): rims, dots, auras

    // s012: a snapshot asked for, taken on the next frame.
    struct Snap {
        std::string path;
        double      scale = 2;
        std::function<void(bool, const std::string&)> done;
    };
    std::optional<Snap>   m_snap;

    // s013: a fly-through being made.
    struct Rec {
        std::string                 path;
        int                         w = 1920, h = 1080, fps = 30;
        model::space::Tour          tour;
        int                         frame = 0, frames = 1;
        core::Recorder              enc;
        GLuint                      fbo = 0, tex = 0;
        bool                        gl_failed = false;
        // Put back afterwards.
        model::Camera               saved_cam;
        model::Uuid                 saved_scope;
        std::vector<model::Uuid>    saved_sel;
        // The encoder's last seconds run on a thread; the main loop polls.
        std::thread                 finisher;
        std::atomic<bool>           finished{false};
        bool                        finishing = false;
        bool                        enc_ok = false;
        std::string                 enc_why;
        sigc::connection            poll;          // the main loop's check for the end
        std::function<void(bool, const std::string&)> done;
    };
    std::unique_ptr<Rec>  m_rec;

    // M6: editing + the hint card.
    IdeaEditor            m_editor;
    model::Uuid           m_hint;                    // the idea the card is about ("" = none)
    sigc::connection      m_hint_timer;
    Face                  m_hint_face;               // w / h: screen px, kHintMargin round the card
    static constexpr double kHintMargin = 8;         // px: room for the card's shadow

    // s009: navigation (not saved, not steps).
    model::Uuid                m_anchor;             // "" = none: the camera orbits a point (the focus by default)
    std::optional<model::Vec3> m_anchor_at;          // where it was when last arranged
    bool                       m_flying = false;
    std::set<guint>            m_held;               // fly keys held down (lower case; GDK_KEY_Shift_L = fast)
    gint64                     m_fly_t = 0;          // last fly step
    SpaceJump                  m_jump;

    sigc::signal<void()> m_focus_changed, m_mode_changed, m_scope_changed;
    sigc::signal<void()> m_camera_moved, m_nav_changed;
    sigc::signal<void()> m_glow_changed;             // s010
};

}  // namespace noodle
