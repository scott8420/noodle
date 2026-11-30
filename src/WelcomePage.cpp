#include "WelcomePage.hpp"

#include <gtkmm/image.h>
#include <filesystem>

namespace noodle {

WelcomePage::WelcomePage(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::VERTICAL, 0),
      m_column("shell.welcome.column", Gtk::Orientation::VERTICAL, 12),
      m_recent_title("shell.welcome.recent_title", "Recent maps"),
      m_recent_list("shell.welcome.recent_list", Gtk::Orientation::VERTICAL, 4),
      m_new("shell.welcome.new") {
    add_css_class("background");   // opaque, from the theme: the views do not show through
    set_hexpand(true);
    set_vexpand(true);

    m_column.set_halign(Gtk::Align::CENTER);
    m_column.set_valign(Gtk::Align::CENTER);
    m_column.set_size_request(320, -1);
    m_column.set_vexpand(true);

    auto logo = Gtk::make_managed<Gtk::Image>();
    logo->set_from_icon_name("io.github.scott8420.Noodle");
    logo->set_pixel_size(96);
    logo->set_margin_bottom(4);
    m_column.append(*logo);

    auto title = Gtk::make_managed<Gtk::Label>("No map open");
    title->add_css_class("title-1");
    m_column.append(*title);
    auto sub = Gtk::make_managed<Gtk::Label>("Start a map, or open one you made before.");
    sub->add_css_class("dim-label");
    sub->set_margin_bottom(8);
    m_column.append(*sub);

    auto buttons = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    buttons->set_halign(Gtk::Align::CENTER);
    buttons->set_homogeneous(true);
    m_new.set_label("New Map");
    m_new.add_css_class("suggested-action");
    m_new.signal_clicked().connect([this] { if (on_new) on_new(); });
    auto open = Gtk::make_managed<Gtk::Button>("Open…");
    open->signal_clicked().connect([this] { if (on_open) on_open(); });
    auto example = Gtk::make_managed<Gtk::Button>("Example");
    example->set_tooltip_text("Open the HSV Colour Model example");
    example->signal_clicked().connect([this] { if (on_example) on_example(); });
    buttons->append(m_new);
    buttons->append(*open);
    buttons->append(*example);
    m_column.append(*buttons);

    m_recent_title.add_css_class("heading");
    m_recent_title.set_xalign(0.0f);
    m_recent_title.set_margin_top(16);
    m_column.append(m_recent_title);
    m_column.append(m_recent_list);

    append(m_column);
    set_recents({}, {});
}

void WelcomePage::set_recents(const std::vector<std::string>& paths, const std::vector<std::string>& labels) {
    while (auto* c = m_recent_list.get_first_child()) m_recent_list.remove(*c);
    for (std::size_t i = 0; i < paths.size() && i < labels.size(); ++i) {
        const std::string path = paths[i];
        auto row = Gtk::make_managed<Gtk::Button>();
        row->add_css_class("flat");
        auto box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 0);
        auto name = Gtk::make_managed<Gtk::Label>(labels[i]);
        name->set_xalign(0.0f);
        name->set_ellipsize(Pango::EllipsizeMode::END);
        auto where = Gtk::make_managed<Gtk::Label>(std::filesystem::path(path).parent_path().string());
        where->set_xalign(0.0f);
        where->set_ellipsize(Pango::EllipsizeMode::START);
        where->add_css_class("dim-label");
        where->add_css_class("caption");
        box->append(*name);
        box->append(*where);
        row->set_child(*box);
        row->set_tooltip_text(path);
        row->signal_clicked().connect([this, path] { if (on_recent) on_recent(path); });
        m_recent_list.append(*row);
    }
    m_recent_title.set_visible(!paths.empty());
    m_recent_list.set_visible(!paths.empty());
}

void WelcomePage::focus_first() {
    m_new.grab_focus();
}

}  // namespace noodle
