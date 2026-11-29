#include "FilterButton.hpp"
#include "Log.hpp"
#include "model/Outline.hpp"

#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/separator.h>

// FilterButton.cpp -- see the header.

namespace noodle {

namespace {
std::string plural(model::Kind k) {
    switch (k) {
        case model::Kind::Core:          return "Cores";
        case model::Kind::Part:          return "Parts";
        case model::Kind::Embellishment: return "Embellishments";
        case model::Kind::Container:     return "Containers";
    }
    return "Ideas";
}
}  // namespace

FilterButton::FilterButton(model::Map& map)
    : widgets::MenuButton("shell.filter"), m_map(map), m_heading("shell.filter.heading") {
    set_icon_name("noodle-filter-symbolic");
    set_has_frame(false);
    set_tooltip_text("Filter: which kinds this view shows");

    auto* box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 6);
    box->set_margin(10);
    m_heading.set_xalign(0);
    m_heading.add_css_class("heading");
    box->append(m_heading);
    for (std::size_t k = 0; k < m_checks.size(); ++k) {
        const model::Kind kind = model::kAllKinds[k];
        m_checks[k].signal_toggled().connect([this, kind, k] {
            if (m_syncing) return;
            model::Filter f = m_map.view(m_view).filter;
            if (m_checks[k].get_active()) f.hidden.erase(kind); else f.hidden.insert(kind);
            set_filter(f);
        });
        box->append(m_checks[k]);
    }
    box->append(*Gtk::make_managed<Gtk::Separator>());
    auto* presets = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    presets->set_homogeneous(true);
    const auto preset = [&](const char* label, const char* tip, model::Filter (*f)()) {
        auto* b = Gtk::make_managed<Gtk::Button>(label);
        b->set_tooltip_text(tip);
        b->signal_clicked().connect([this, f] { set_filter(f()); });
        presets->append(*b);
    };
    preset("Everything", "Show every kind", &model::outline::everything);
    preset("Cores only", "Only cores (and the containers they sit in)", &model::outline::cores_only);
    preset("No extras", "Hide embellishments", &model::outline::no_embellishments);
    box->append(*presets);
    auto* note = Gtk::make_managed<Gtk::Label>("Each view keeps its own filter. Not an undo step.");
    note->add_css_class("dim-label");
    note->add_css_class("caption");
    note->set_xalign(0);
    box->append(*note);
    m_pop.set_child(*box);
    m_pop.signal_show().connect([this] { sync(); });
    set_popover(m_pop);
}

void FilterButton::set_view(const model::ViewId& v, const std::string& label) {
    m_view = v;
    m_label = label;
    sync();
}

void FilterButton::sync() {
    m_syncing = true;
    const auto& f = m_map.view(m_view).filter;
    const auto n = model::outline::kind_counts(m_map);
    m_heading.set_text("Show in " + m_label);
    for (std::size_t k = 0; k < m_checks.size(); ++k) {
        const model::Kind kind = model::kAllKinds[k];
        m_checks[k].set_label(plural(kind) + "  (" + std::to_string(n.at(kind)) + ")");
        m_checks[k].set_active(f.shows(kind));
    }
    m_syncing = false;
    if (f.hidden.empty()) {
        remove_css_class("filter-on");
        set_tooltip_text("Filter: which kinds the " + m_label + " shows");
    } else {
        add_css_class("filter-on");
        std::string what;
        for (model::Kind k : f.hidden) what += (what.empty() ? "" : ", ") + plural(k);
        set_tooltip_text("Filter on -- the " + m_label + " hides " + what);
    }
}

void FilterButton::set_filter(const model::Filter& f) {
    if (m_view.empty() || m_map.view(m_view).filter == f) { sync(); return; }
    m_map.view_mut(m_view).filter = f;   // navigation-like: not a step (model.md)
    if (auto lg = log::get(log::Area::Shell)) lg->info("filter: {} hides {} kind(s)", m_view, f.hidden.size());
    sync();
    m_changed.emit();
}

}  // namespace noodle
