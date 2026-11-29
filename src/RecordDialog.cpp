#include "RecordDialog.hpp"
#include "Registry.hpp"
#include "SpaceView.hpp"

#include <glibmm/main.h>
#include <gtkmm/headerbar.h>

namespace noodle {

RecordDialog::RecordDialog(Gtk::Window& parent, SpaceView& space, const std::string& file_name)
    : m_space(space),
      m_page("shell.record.page", Gtk::Orientation::VERTICAL),
      m_heading("shell.record.heading"),
      m_bar("shell.record.bar"),
      m_status("shell.record.status"),
      m_cancel("shell.record.cancel", "Cancel") {
    set_name("shell.record");
    registry::add("shell.record", this);
    set_title("Fly-through");
    set_modal(true);
    set_resizable(false);
    set_transient_for(parent);
    set_deletable(false);   // Cancel is the way out: it deletes the part-made file
    set_default_size(420, -1);
    auto* hb = Gtk::make_managed<Gtk::HeaderBar>();
    hb->set_show_title_buttons(false);
    set_titlebar(*hb);

    m_page.set_spacing(12);
    m_page.set_margin(24);
    m_heading.set_markup("<b>Filming the Space view</b>");
    m_heading.set_xalign(0);
    m_status.set_xalign(0);
    m_status.add_css_class("dim-label");
    m_status.set_text("Starting…  → " + file_name);
    m_bar.set_show_text(false);
    m_cancel.set_halign(Gtk::Align::END);
    m_cancel.signal_clicked().connect([this] { m_space.cancel_recording(); });
    m_page.append(m_heading);
    m_page.append(m_bar);
    m_page.append(m_status);
    m_page.append(m_cancel);
    set_child(m_page);

    m_timer = Glib::signal_timeout().connect([this] { refresh(); return true; }, 120);
}

RecordDialog::~RecordDialog() {
    m_timer.disconnect();
    registry::remove(this);
}

void RecordDialog::refresh() {
    if (!m_space.recording()) return;
    m_bar.set_fraction(m_space.record_progress());
    m_status.set_text(m_space.record_status());
}

}  // namespace noodle
