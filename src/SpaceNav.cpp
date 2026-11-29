#include "SpaceNav.hpp"
#include "model/SpaceNav.hpp"

#include <glibmm/main.h>
#include <glibmm/markup.h>
#include <gtkmm/eventcontrollermotion.h>
#include <gtkmm/gestureclick.h>

#include <cmath>

// SpaceNav.cpp -- see the header. The gizmo's numbers are model::space::gizmo
// (selftested); this only paints them.

namespace noodle {

namespace sp = model::space;

namespace {
constexpr int    kSize = 112;     // the gizmo, px square
constexpr double kArm = 38;       // an axis at full length, px
constexpr double kEndR = 9;       // the labelled end's disc, px
constexpr double kBackR = 6.5;    // the other end's, px
struct Rgb { double r, g, b; };
constexpr Rgb kAxisRgb[3] = {{0.94, 0.33, 0.31}, {0.47, 0.80, 0.36}, {0.36, 0.56, 0.96}};   // X red, Y green, Z blue
constexpr const char* kAxisHex[3] = {"#f0544f", "#78cc5c", "#5c8ff5"};
constexpr const char* kAxisName = "XYZ";
}

SpaceNav::SpaceNav(SpaceView& space, const model::Map& map)
    : widgets::Box("space.nav", Gtk::Orientation::VERTICAL, 6),
      m_space(space),
      m_map(map),
      m_readout("space.nav.readout") {
    add_css_class("osd");
    add_css_class("space-nav");
    set_halign(Gtk::Align::END);
    set_valign(Gtk::Align::END);
    set_margin_end(14);
    set_margin_bottom(14);

    m_readout.set_xalign(0);
    m_readout.set_wrap(true);
    m_readout.set_max_width_chars(42);
    m_readout.set_margin_start(6);
    m_readout.set_margin_end(6);
    m_readout.set_margin_top(4);
    append(m_readout);

    auto* row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    m_gizmo.set_name("space.nav.gizmo");
    m_gizmo.set_content_width(kSize);
    m_gizmo.set_content_height(kSize);
    m_gizmo.set_draw_func(sigc::mem_fun(*this, &SpaceNav::draw_gizmo));
    m_gizmo.set_tooltip_text("Click an axis to look along it (again: turn round)");
    {
        auto click = Gtk::GestureClick::create();
        click->signal_released().connect([this](int, double x, double y) {
            const auto ends = sp::gizmo(m_space.camera_basis());
            const int k = end_at(x, y);
            if (k >= 0) m_space.snap_to_axis(ends[k].axis, ends[k].sign);
            m_space.grab_focus();
        });
        m_gizmo.add_controller(click);
        auto motion = Gtk::EventControllerMotion::create();
        motion->signal_motion().connect([this](double x, double y) {
            const int k = end_at(x, y);
            if (k == m_hover) return;
            m_hover = k;
            if (k >= 0) {
                const auto e = sp::gizmo(m_space.camera_basis())[k];
                m_gizmo.set_tooltip_text(std::string("Look from ") + (e.sign > 0 ? "+" : "−") + kAxisName[e.axis] +
                                         "  (click again: from the other side)");
            } else {
                m_gizmo.set_tooltip_text("Click an axis to look along it (again: turn round)");
            }
            m_gizmo.queue_draw();
        });
        motion->signal_leave().connect([this] { m_hover = -1; m_gizmo.queue_draw(); });
        m_gizmo.add_controller(motion);
    }
    row->append(m_gizmo);

    m_pad.set_valign(Gtk::Align::CENTER);
    m_pad.set_row_spacing(1);
    m_pad.set_column_spacing(1);
    auto pad = [this](const char* name, const char* icon, const char* tip, int col, int r, std::function<void()> f) {
        auto b = std::make_unique<widgets::Button>(name);
        b->set_icon_name(icon);
        b->set_tooltip_text(tip);
        b->add_css_class("flat");
        b->set_focus_on_click(false);
        b->signal_clicked().connect([this, f = std::move(f)] { f(); m_space.grab_focus(); });
        m_pad.attach(*b, col, r);
        m_buttons.push_back(std::move(b));
    };
    pad("space.nav.up",    "go-up-symbolic",       "Hop to the nearest idea above  (↑)", 1, 0, [this] { m_space.hop(0, -1); });
    pad("space.nav.left",  "go-previous-symbolic", "Hop to the nearest idea left  (←)",  0, 1, [this] { m_space.hop(-1, 0); });
    pad("space.nav.jump",  "noodle-space-jump-symbolic", "Jump to an idea by name  (Ctrl+F, /)", 1, 1, [this] { m_space.open_jump(); });
    pad("space.nav.right", "go-next-symbolic",     "Hop to the nearest idea right  (→)", 2, 1, [this] { m_space.hop(1, 0); });
    pad("space.nav.down",  "go-down-symbolic",     "Hop to the nearest idea below  (↓)", 1, 2, [this] { m_space.hop(0, 1); });
    row->append(m_pad);
    append(*row);

    // The view says so while it draws; changing a label then would resize this
    // card in the middle of GTK's frame, so the update waits for the next
    // frame's start (a one-shot tick: before layout and paint). Not an idle --
    // while Space animates, idles starve.
    auto later = [this] {
        if (m_tick || !get_visible()) return;
        m_tick = add_tick_callback([this](const Glib::RefPtr<Gdk::FrameClock>&) {
            m_tick = 0;
            refresh();
            return false;
        });
    };
    m_space.signal_camera_moved().connect(later);
    m_space.signal_nav_changed().connect(later);
    m_readout.set_markup("<b>Orbiting</b>  the map");
}

int SpaceNav::end_at(double x, double y) const {
    const double c = kSize / 2.0;
    const auto ends = sp::gizmo(m_space.camera_basis());
    return sp::gizmo_hit(ends, (x - c) / kArm, (c - y) / kArm, (kEndR + 2) / kArm);
}

void SpaceNav::draw_gizmo(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) {
    const double cx = w / 2.0, cy = h / 2.0;
    // The sphere it sits on: a soft disc, lit from the top left.
    auto g = Cairo::RadialGradient::create(cx - 14, cy - 16, 4, cx, cy, kArm + 14);
    g->add_color_stop_rgba(0, 1, 1, 1, 0.16);
    g->add_color_stop_rgba(1, 1, 1, 1, 0.03);
    cr->arc(cx, cy, kArm + 13, 0, 2 * M_PI);
    cr->set_source(g);
    cr->fill_preserve();
    cr->set_source_rgba(1, 1, 1, 0.14);
    cr->set_line_width(1);
    cr->stroke();

    const auto ends = sp::gizmo(m_space.camera_basis());
    for (std::size_t k = 0; k < ends.size(); ++k) {
        const auto& e = ends[k];
        const auto& c = kAxisRgb[e.axis];
        const double x = cx + e.x * kArm, y = cy - e.y * kArm;
        const double a = 0.45 + 0.55 * (e.depth + 1) / 2;   // the far side dims
        cr->set_line_cap(Cairo::Context::LineCap::ROUND);
        cr->set_line_width(e.sign > 0 ? 2.6 : 1.6);
        cr->set_source_rgba(c.r, c.g, c.b, a * (e.sign > 0 ? 1 : 0.55));
        cr->move_to(cx, cy);
        cr->line_to(x, y);
        cr->stroke();
        const bool hot = int(k) == m_hover;
        if (e.sign > 0) {
            cr->arc(x, y, kEndR + (hot ? 1.5 : 0), 0, 2 * M_PI);
            cr->set_source_rgba(c.r, c.g, c.b, a);
            cr->fill();
            // The letter, dark on the disc.
            cr->select_font_face("Sans", Cairo::ToyFontFace::Slant::NORMAL, Cairo::ToyFontFace::Weight::BOLD);
            cr->set_font_size(11);
            const std::string t(1, kAxisName[e.axis]);
            Cairo::TextExtents te;
            cr->get_text_extents(t, te);
            cr->move_to(x - te.width / 2 - te.x_bearing, y - te.height / 2 - te.y_bearing);
            cr->set_source_rgba(0.08, 0.08, 0.1, a);
            cr->show_text(t);
        } else {
            cr->arc(x, y, kBackR + (hot ? 1.5 : 0), 0, 2 * M_PI);
            cr->set_source_rgba(c.r, c.g, c.b, a * 0.3);
            cr->fill_preserve();
            cr->set_source_rgba(c.r, c.g, c.b, a);
            cr->set_line_width(1.3);
            cr->stroke();
        }
        if (hot) {
            cr->arc(x, y, (e.sign > 0 ? kEndR : kBackR) + 4, 0, 2 * M_PI);
            cr->set_source_rgba(1, 1, 1, 0.7);
            cr->set_line_width(1.2);
            cr->stroke();
        }
    }
}

void SpaceNav::refresh() {
    if (!get_visible()) return;
    m_gizmo.queue_draw();
    const auto n = m_space.nav_state();
    auto esc = [](const std::string& s) { return std::string(Glib::Markup::escape_text(s)); };
    std::string m;
    if (n.flying) m = "<b>Flying</b>  WASD \u00b7 Q/E \u00b7 drag to look \u00b7 F lands\n";
    else if (!n.anchor_title.empty()) m = std::string("<b>") + (n.anchored ? "Anchored on" : "Orbiting") + "</b>  " + esc(n.anchor_title) + "\n";
    else m = "<b>Orbiting</b>  a point in space\n";
    char d[32];
    std::snprintf(d, sizeof d, "%.1f", n.where.distance);
    m += std::string(d) + (n.flying && !n.anchor_title.empty() ? " from " + esc(n.anchor_title) : std::string(" away")) + "   ";
    const double v[3] = {n.where.rel.x, n.where.rel.y, n.where.rel.z};
    for (int a = 0; a < 3; ++a)
        m += std::string("<span foreground=\"") + kAxisHex[a] + "\">" + kAxisName[a] + "</span> " + sp::signed1(v[a]) + (a < 2 ? "  " : "");
    m += "\n";
    if (n.anchor_container) m += n.where.in_anchor ? "<b>Inside</b> it" : "<b>Outside</b> it";
    if (!n.inside_title.empty() && n.where.inside != n.anchor_id)
        m += std::string(n.anchor_container ? "  ·  " : "") + "<b>Inside</b>  " + esc(n.inside_title);
    else if (!n.anchor_container && !n.scope_title.empty())
        m += "<b>Outside</b>  " + esc(n.scope_title) + "\u2019s sphere";   // in it by the breadcrumb, not by where the eye is
    else if (!n.anchor_container)
        m += "<b>Outside</b> every container";
    if (m != m_last) {
        m_last = m;
        m_readout.set_markup(m);
    }
}

}  // namespace noodle
