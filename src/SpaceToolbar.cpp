#include "SpaceToolbar.hpp"

#include <gtkmm/separator.h>

// SpaceToolbar.cpp -- see the header. Built once; afterwards it mirrors the
// view's mode and forwards clicks.

namespace noodle {

using Mode = SpaceView::Mode;

SpaceToolbar::SpaceToolbar(SpaceView& space)
    : widgets::Box("space.toolbar", Gtk::Orientation::VERTICAL, 2),
      m_space(space),
      m_sphere("space.toolbar.sphere"),
      m_rings("space.toolbar.rings") {
    add_css_class("osd");
    add_css_class("canvas-toolbar");   // the same card as the canvas's strip
    set_halign(Gtk::Align::START);
    set_valign(Gtk::Align::CENTER);
    set_margin_start(34);              // clear of the Hints drawer's pull tab

    auto mode_button = [this](widgets::ToggleButton& b, const char* icon, const char* tip, Mode m) {
        b.set_icon_name(icon);
        b.set_tooltip_text(tip);
        b.add_css_class("flat");
        b.set_focus_on_click(false);
        b.signal_toggled().connect([this, &b, m] {
            if (m_syncing || !b.get_active()) return;
            m_space.set_mode(m);
            m_space.grab_focus();
        });
        append(b);
    };
    mode_button(m_sphere, "noodle-space-sphere-symbolic", "Sphere -- shells around the focus, hop = distance  (S)", Mode::Sphere);
    mode_button(m_rings, "noodle-space-rings-symbolic", "Rings -- one ring per hop, stacked back  (R)", Mode::Rings);
    m_rings.set_group(m_sphere);

    auto sep = Gtk::make_managed<Gtk::Separator>(Gtk::Orientation::HORIZONTAL);
    sep->set_margin_top(3);
    sep->set_margin_bottom(3);
    append(*sep);

    add_button("space.toolbar.focus", "noodle-space-focus-symbolic",
               "Bring the selected idea to the centre  (Enter; or double-click it -- a container: fly inside)", [this] { m_space.focus_selected(); });
    add_button("space.toolbar.zoom_in",  "zoom-in-symbolic",  "Closer  (+; or scroll)", [this] { m_space.zoom_step(1.25); });
    add_button("space.toolbar.zoom_out", "zoom-out-symbolic", "Farther  (−)", [this] { m_space.zoom_step(1 / 1.25); });
    add_button("space.toolbar.fit",      "zoom-fit-best-symbolic", "Fit the map, or the container you are in  (Home)", [this] { m_space.fit(); });
    m_up = add_button("space.toolbar.up", "go-up-symbolic", "Up a level, out of this container  (Backspace)", [this] { m_space.leave(); });

    // s008 (M6): editing in Space, and the settle.
    auto sep2 = Gtk::make_managed<Gtk::Separator>(Gtk::Orientation::HORIZONTAL);
    sep2->set_margin_top(3);
    sep2->set_margin_bottom(3);
    append(*sep2);
    add_button("space.toolbar.add",  "list-add-symbolic", "New idea off the selection -- it blooms out of it  (Tab; N: on its own)", [this] { m_space.add_linked(); });
    add_button("space.toolbar.edit", "document-edit-symbolic", "Edit the selected idea  (F2)", [this] { m_space.edit_selection(); });
    add_button("space.toolbar.tidy", "noodle-tidy-symbolic", "Tidy -- everything settles into orbit", [this] { m_space.tidy(); });

    m_space.signal_mode_changed().connect(sigc::mem_fun(*this, &SpaceToolbar::sync));
    m_space.signal_scope_changed().connect(sigc::mem_fun(*this, &SpaceToolbar::sync));
    sync();
}

widgets::Button* SpaceToolbar::add_button(const char* name, const char* icon, const char* tip, std::function<void()> on_click) {
    auto b = std::make_unique<widgets::Button>(name);
    b->set_icon_name(icon);
    b->set_tooltip_text(tip);
    b->add_css_class("flat");
    b->set_focus_on_click(false);
    b->signal_clicked().connect([this, f = std::move(on_click)] { f(); m_space.grab_focus(); });
    append(*b);
    m_buttons.push_back(std::move(b));
    return m_buttons.back().get();
}

void SpaceToolbar::sync() {
    m_syncing = true;
    (m_space.mode() == Mode::Rings ? m_rings : m_sphere).set_active(true);
    if (m_up) m_up->set_sensitive(!m_space.scope().empty());
    m_syncing = false;
}

}  // namespace noodle
