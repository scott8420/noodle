#include "SpaceCrumbs.hpp"

#include <glibmm/markup.h>
#include <gtkmm/button.h>
#include <gtkmm/label.h>

// SpaceCrumbs.cpp -- see the header. Rebuilt whenever the scope changes; the
// children are managed (the Box owns them), so a rebuild just drops them.

namespace noodle {

SpaceCrumbs::SpaceCrumbs(SpaceView& space, const model::Map& map)
    : widgets::Box("space.crumbs", Gtk::Orientation::HORIZONTAL, 2), m_space(space), m_map(map) {
    add_css_class("osd");
    add_css_class("space-crumbs");
    set_halign(Gtk::Align::CENTER);
    set_valign(Gtk::Align::START);
    set_margin_top(10);
    m_space.signal_scope_changed().connect(sigc::mem_fun(*this, &SpaceCrumbs::rebuild));
    rebuild();
}

void SpaceCrumbs::set_active(bool in_space) {
    m_active = in_space;
    rebuild();
}

void SpaceCrumbs::rebuild() {
    while (auto* c = get_first_child()) remove(*c);
    const auto path = m_space.scope_path();
    set_visible(m_active && !path.empty());
    if (path.empty()) return;

    auto crumb = [this](const Glib::ustring& text, const model::Uuid& to, const Glib::ustring& tip) {
        auto* b = Gtk::make_managed<Gtk::Button>(text);
        b->add_css_class("flat");
        b->set_focus_on_click(false);
        b->set_tooltip_text(tip);
        b->signal_clicked().connect([this, to] { m_space.leave_to(to); m_space.grab_focus(); });
        append(*b);
    };
    auto sep = [this] {
        auto* l = Gtk::make_managed<Gtk::Label>("›");   // ›
        l->add_css_class("dim-label");
        append(*l);
    };
    auto name = [this](const model::Uuid& id) {
        const auto* i = m_map.idea(id);
        return Glib::ustring(i && !i->title.empty() ? i->title : std::string("Untitled"));
    };
    crumb(m_map.title().empty() ? "Map" : Glib::ustring(m_map.title()), "", "Back out to the whole map");
    for (std::size_t k = 0; k + 1 < path.size(); ++k) {
        sep();
        crumb(name(path[k]), path[k], "Back out to " + name(path[k]));
    }
    sep();
    auto* here = Gtk::make_managed<Gtk::Label>();
    here->set_markup("<b>" + Glib::Markup::escape_text(name(path.back())) + "</b>");
    here->set_margin_start(6);
    here->set_margin_end(8);
    append(*here);
}

}  // namespace noodle
