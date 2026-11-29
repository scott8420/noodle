#pragma once
// CanvasView -- the freeform 2D view (M2, s003): a Gtk::DrawingArea drawing
// the map with Cairo + Pango on dark, and turning gestures into model::verbs.
//
// Split class (RULES: "One class, many .cpp files"); this header is the index.
//   CanvasView.cpp        -- lifecycle, camera <-> screen, the scene, selection,
//                            the verbs the Shell and the input call
//   CanvasView_draw.cpp   -- on_draw: background, frames, threads, blocks,
//                            rubber band, the hover hint card
//   CanvasView_input.cpp  -- gestures, keys, scroll / pinch, the edit popover
//   CanvasView_export.cpp -- s012 (M8): the whole map as a PNG / SVG / PDF
//
// The rules it keeps:
//   * Every edit is ONE call into model::verbs (the journal's one door). A move
//     is drag_begin .. drag_to .. drag_end pins in view "canvas" -- one step,
//     Escape cancels; a drop into a container is move_into INSIDE that gesture,
//     so it undoes with the move.
//   * Selection, hover, pan and zoom are not steps (R9.1). Pan / zoom live in
//     the map's "canvas" Camera (target = world point at the centre,
//     distance = 10 / zoom), saved with the map, never undone.
//   * Geometry (where things are, frames, hits, drops) is model::canvas --
//     GTK-free and selftested. This class measures text and paints.
#include "IdeaEditor.hpp"
#include "model/CanvasGeom.hpp"
#include "model/Map.hpp"

#include <gtkmm/drawingarea.h>
#include <pangomm/layout.h>
#include <sigc++/signal.h>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace Gtk { class GestureDrag; class EventControllerScroll; }

namespace noodle {

class CanvasView : public Gtk::DrawingArea {
public:
    CanvasView(model::Map& map, model::MapJournal& journal);
    ~CanvasView() override;

    // ── the Shell's side ────────────────────────────────────────────────────
    void map_changed();                                  // category: lifecycle: a write happened -> redraw
    void map_replaced();                                 // category: lifecycle: New / Open -> forget selection, hover, drag
    std::vector<std::string> selection_keys() const;     // category: selection: for the journal ("i:<uuid>", "t:<uuid>")
    void apply_keys(const std::vector<std::string>& k);  // category: selection: what undo / redo hand back
    bool has_selection() const { return !m_sel.empty() || !m_sel_thread.empty(); }
    sigc::signal<void()>& signal_selection_changed() { return m_sel_changed; }

    // Verbs the menu and the keys share.
    void add_free();                                     // category: verbs: a new idea at the centre (a Core)
    void add_linked();                                   // category: verbs: a new idea off the selection (Tab)
    void link_selected();                                // category: verbs: thread the two selected ideas (L)
    void delete_selection();                             // category: verbs: Delete / BackSpace
    void edit_selection();                               // category: verbs: Enter / F2 / double-click -> popover
    void tidy();                                         // category: verbs: forget the hand positions, settle (one step)
    void fit();                                          // category: camera: everything in view (Home)
    void reset_zoom();                                   // category: camera: 1:1 (Ctrl+0)
    void zoom_step(double factor);                       // category: camera: about the centre (toolbar)
    // s006: what covers the canvas's left edge (the toolbar) -- fit centres
    // the map in what is left. px, asked at each fit; null = nothing.
    void set_left_inset(std::function<int()> f) { m_left_inset = std::move(f); }

    // s012 (M8): the whole map (this view's filter applied) as a picture, the
    // way the canvas draws it at 1:1 -- no selection, hover, hint or grid.
    // PNG at 2x; SVG / PDF in points (1 canvas px = 1 pt). "" = written, else why not.
    enum class Picture { Png, Svg, Pdf };
    std::string export_picture(const std::string& path, Picture kind);   // category: export
    static constexpr double kExportPad = 40;     // world px round the map
    static constexpr double kPngScale  = 2;      // PNG pixels per canvas px

    // s005 -- the tool the left button uses (the toolbar and keys set it).
    //   Select  the s003 gestures: click / drag an idea, band on empty, Shift: thread
    //   Band    a rubber band from anywhere, even starting on an idea
    //   Pan     left drag moves the camera
    //   Place   a click makes an idea of the stamp's kind + shape there
    //           (inside a container if on its floor); then back to Select
    //   Link    drag from idea to idea: a thread (no Shift needed)
    // A tool is not a step and not saved (like selection, R9.1).
    enum class Tool { Select, Band, Pan, Place, Link };
    struct Stamp {
        model::Kind  kind  = model::Kind::Part;
        model::Shape shape = model::Shape::Rounded;
        bool operator==(const Stamp&) const = default;
    };
    void set_tool(Tool t, Stamp stamp);                  // category: tools
    void set_tool(Tool t) { set_tool(t, m_stamp); }      // category: tools (keeps the last stamp)
    Tool tool() const { return m_tool; }
    const Stamp& stamp() const { return m_stamp; }
    sigc::signal<void()>& signal_tool_changed() { return m_tool_changed; }

private:
    // ── CanvasView.cpp ──────────────────────────────────────────────────────
    const model::canvas::Scene& scene();                 // category: scene: arranged on demand, cached until a write
    const model::canvas::Scene& painted();               // category: scene: what to paint now (mid-settle: in between)
    void start_settle();                                 // category: scene: the layout moved things -> glide there
    model::canvas::Size measure(const model::Idea& i);   // category: scene: text -> block size (cached)
    Glib::RefPtr<Pango::Layout> title_layout(const model::Idea& i);   // category: scene: the block's text
    double zoom() const;                                 // category: camera
    void to_screen(double wx, double wy, double& sx, double& sy) const;   // category: camera
    void to_world(double sx, double sy, double& wx, double& wy) const;    // category: camera
    void pan_by(double dx_screen, double dy_screen);     // category: camera
    void zoom_at(double factor, double sx, double sy);   // category: camera: keep the point under the pointer
    std::string hit_thread(double wx, double wy) const;  // category: scene: the thread near a world point
    void select(std::vector<model::Uuid> ids);           // category: selection
    void select_thread(const model::Uuid& id);           // category: selection
    void prune_selection();                              // category: selection: drop what no longer exists
    void add_at(double wx, double wy, const model::Uuid& container);   // category: verbs: double-click on empty
    void place_at(double wx, double wy, const model::Uuid& container); // category: verbs: the Place tool's click
    void update_cursor();                                // category: tools: the pointer shape for tool + hover

    // ── CanvasView_draw.cpp ─────────────────────────────────────────────────
    void on_draw(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h);       // category: draw
    void draw_background(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h);
    void draw_frame(const Cairo::RefPtr<Cairo::Context>& cr, const model::Idea& c);
    void draw_thread(const Cairo::RefPtr<Cairo::Context>& cr, const model::Thread& t);
    void draw_block(const Cairo::RefPtr<Cairo::Context>& cr, const model::Idea& i);
    void draw_hint(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h);     // category: draw: the hint card (R1.5)
    void draw_empty(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h);

    // ── CanvasView_input.cpp ────────────────────────────────────────────────
    void build_input();                                  // category: input: controllers
    void on_press(int n, double x, double y);            // category: input: double-click
    void on_drag_begin(double x, double y);              // category: input: left drag
    void on_drag_update(double dx, double dy);
    void on_drag_end(double dx, double dy);
    void on_pan_begin(double x, double y);               // category: input: middle / right drag
    void on_pan_update(double dx, double dy);
    void on_motion(double x, double y);                  // category: input: hover + hint timer
    void on_leave();
    bool on_scroll(double dx, double dy);
    bool on_key(guint keyval, guint code, Gdk::ModifierType state);
    void nudge(double dx, double dy);                    // category: input: arrows -- one step per press
    void cancel_drag();                                  // category: input: Escape mid-drag
    void open_editor(const model::Uuid& id);             // category: input: popover over the idea

    model::Map&        m_map;
    model::MapJournal& m_journal;

    // Scene cache. Invalidated by every map write (map_changed) and by a drag.
    std::optional<model::canvas::Scene> m_scene;
    double                              m_zoom_override = 0;   // s012: > 0 while exporting (1:1)
    // The settle (R5.3 / R6.2): when a new scene moves what was on screen, each
    // box glides from where it was painted to where it now is. Paint only --
    // hits use the final scene. Never during a drag (the scene is frozen).
    std::optional<model::canvas::Scene> m_shown;          // the last scene painted
    std::optional<model::canvas::Scene> m_between;        // mid-settle: what is painted
    std::map<model::Uuid, model::canvas::Rect> m_from;    // where each moving box started
    std::map<model::Uuid, model::Vec3>         m_from_at;
    gint64                                     m_settle_t0 = 0;
    double                                     m_settle_ms = 450;
    guint                                      m_tick = 0;
    const model::canvas::Scene*                m_paint = nullptr;   // set for the length of on_draw
    std::map<model::Uuid, model::Vec3>         m_frozen;  // every idea at the press of a move
    std::map<std::string, model::canvas::Size> m_sizes;   // "<shape>|<kind>|<title>" -> size

    // Selection (not undoable): ideas, or one thread.
    std::vector<model::Uuid> m_sel;
    model::Uuid              m_sel_thread;
    sigc::signal<void()>     m_sel_changed;

    // Hover + the hint card.
    model::Uuid      m_hover, m_hover_thread;
    model::Uuid      m_hint;                 // the idea the card is about ("" = no card)
    double           m_px = 0, m_py = 0;     // pointer, screen
    sigc::connection m_hint_timer;

    // The left-button gesture in flight.
    enum class Drag { None, Pending, Move, Band, Link, Pan, Place };
    Drag                       m_drag = Drag::None;
    double                     m_x0 = 0, m_y0 = 0;         // press, screen
    model::Uuid                m_press_on;                 // what the press hit
    bool                       m_press_toggle = false;     // Ctrl / Shift press
    bool                       m_link_ok = false;          // Shift press: a drag draws a thread
    std::vector<model::Uuid>   m_moving;                   // ideas the drag moves
    std::map<model::Uuid, model::Vec3> m_start;            // their positions at press
    model::Uuid                m_drop;                     // the frame a drop would land in
    double                     m_pan_tx = 0, m_pan_ty = 0; // camera target at pan start
    Glib::RefPtr<Gtk::GestureDrag> m_drag_gesture;
    Glib::RefPtr<Gtk::EventControllerScroll> m_scroll_ctl;
    double                     m_pinch = 1;                // pinch scale seen so far

    // s005: the tool.
    Tool                 m_tool = Tool::Select;
    Stamp                m_stamp;
    sigc::signal<void()> m_tool_changed;
    model::Uuid          m_place_in;               // Place: the container the click is in
    std::function<int()> m_left_inset;             // s006: fit keeps clear of the toolbar

    // The edit popover (s008: IdeaEditor, shared with the Space view).
    IdeaEditor    m_editor;
};

}  // namespace noodle
