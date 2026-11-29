#include "CanvasToolbar.hpp"

#include <gtkmm/separator.h>

// CanvasToolbar.cpp -- see the header. Built once; afterwards it only mirrors
// the canvas's tool (sync) and forwards clicks.

namespace noodle {

using Tool = CanvasView::Tool;
using model::Kind;
using model::Shape;

CanvasToolbar::CanvasToolbar(CanvasView& canvas)
    : widgets::Box("canvas.toolbar", Gtk::Orientation::VERTICAL, 2), m_canvas(canvas) {
    add_css_class("osd");             // GNOME's floating-control look, readable on the dark canvas
    add_css_class("canvas-toolbar");  // Css.hpp: padding, radius
    set_halign(Gtk::Align::START);
    set_valign(Gtk::Align::CENTER);
    set_margin_start(34);             // clear of the Hints drawer's pull tab (22 px)

    add_tool("canvas.toolbar.select", "noodle-tool-select-symbolic", "Select and move  (V)", Tool::Select);
    add_tool("canvas.toolbar.band",   "noodle-tool-band-symbolic",   "Band select -- drag a box around ideas  (B)", Tool::Band);
    add_tool("canvas.toolbar.pan",    "noodle-tool-pan-symbolic",    "Pan the camera  (H; right-drag any time)", Tool::Pan);
    add_tool("canvas.toolbar.thread", "noodle-tool-thread-symbolic", "Thread -- drag from one idea to another  (T)", Tool::Link);
    add_separator();
    add_tool("canvas.toolbar.core",   "noodle-shape-core-symbolic",  "New core -- a globe  (1)", Tool::Place, {Kind::Core, Shape::Globe});
    add_tool("canvas.toolbar.part",   "noodle-shape-part-symbolic",  "New part -- rounded  (2)", Tool::Place, {Kind::Part, Shape::Rounded});
    add_tool("canvas.toolbar.embellishment", "noodle-shape-embellishment-symbolic",
             "New embellishment -- a card  (3)", Tool::Place, {Kind::Embellishment, Shape::Rect});
    add_tool("canvas.toolbar.cloud",  "noodle-shape-cloud-symbolic", "New cloud -- a loose part  (4)", Tool::Place, {Kind::Part, Shape::Cloud});
    add_tool("canvas.toolbar.container", "noodle-shape-container-symbolic",
             "New container -- a box to drop ideas in  (5)", Tool::Place, {Kind::Container, Shape::Box});
    add_separator();
    add_button("canvas.toolbar.zoom_in",  "zoom-in-symbolic",  "Zoom in  (+)",  [this] { m_canvas.zoom_step(1.25); });
    add_button("canvas.toolbar.zoom_out", "zoom-out-symbolic", "Zoom out  (−)", [this] { m_canvas.zoom_step(1 / 1.25); });
    add_button("canvas.toolbar.fit",      "zoom-fit-best-symbolic", "Fit the map  (Home)", [this] { m_canvas.fit(); });
    add_button("canvas.toolbar.tidy",     "noodle-tidy-symbolic", "Tidy -- let the layout place everything", [this] { m_canvas.tidy(); });

    m_canvas.signal_tool_changed().connect(sigc::mem_fun(*this, &CanvasToolbar::sync));
    sync();
}

void CanvasToolbar::add_tool(const char* name, const char* icon, const char* tip, Tool tool, CanvasView::Stamp stamp) {
    auto b = std::make_unique<widgets::ToggleButton>(name);
    b->set_icon_name(icon);
    b->set_tooltip_text(tip);
    b->add_css_class("flat");
    b->set_focus_on_click(false);   // the keyboard stays on the canvas
    if (!m_items.empty()) b->set_group(*m_items.front().button);
    auto* raw = b.get();
    b->signal_toggled().connect([this, raw, tool, stamp] {
        if (m_syncing || !raw->get_active()) return;
        m_canvas.set_tool(tool, stamp);
        m_canvas.grab_focus();
    });
    append(*b);
    m_items.push_back({tool, stamp, std::move(b)});
}

void CanvasToolbar::add_button(const char* name, const char* icon, const char* tip, std::function<void()> on_click) {
    auto b = std::make_unique<widgets::Button>(name);
    b->set_icon_name(icon);
    b->set_tooltip_text(tip);
    b->add_css_class("flat");
    b->set_focus_on_click(false);
    b->signal_clicked().connect([this, f = std::move(on_click)] { f(); m_canvas.grab_focus(); });
    append(*b);
    m_buttons.push_back(std::move(b));
}

void CanvasToolbar::add_separator() {
    auto s = Gtk::make_managed<Gtk::Separator>(Gtk::Orientation::HORIZONTAL);
    s->set_margin_top(3);
    s->set_margin_bottom(3);
    append(*s);
}

void CanvasToolbar::sync() {
    m_syncing = true;
    for (auto& it : m_items) {
        const bool on = it.tool == m_canvas.tool() &&
                        (it.tool != Tool::Place || it.stamp == m_canvas.stamp());
        if (on) it.button->set_active(true);   // the group lets the others go
    }
    m_syncing = false;
}

}  // namespace noodle
