#include "IdeaEditor.hpp"
#include "model/Verbs.hpp"

#include <gtkmm/box.h>
#include <gtkmm/label.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/stringlist.h>

#include <vector>

// IdeaEditor.cpp -- see the header. The body is CanvasView's s003 popover,
// moved, unchanged in what it shows and what it writes.

namespace noodle {

using model::Uuid;

IdeaEditor::IdeaEditor(model::Map& map, model::MapJournal& journal, const std::string& name)
    : m_map(map), m_journal(journal) {
    set_name(name);
    set_autohide(true);
    set_position(Gtk::PositionType::BOTTOM);

    auto box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 6);
    box->set_margin(6);
    m_title.set_name(name + ".title");
    m_title.set_width_chars(28);
    m_title.set_placeholder_text("Title");
    m_title.signal_activate().connect([this] { popdown(); });
    box->append(m_title);

    auto row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    auto kl = Gtk::make_managed<Gtk::Label>("Kind");
    kl->add_css_class("dim-label");
    std::vector<Glib::ustring> kinds;
    for (auto k : model::kAllKinds) kinds.emplace_back(std::string(model::kind_name(k)));
    m_kind.set_name(name + ".kind");
    m_kind.set_model(Gtk::StringList::create(kinds));
    m_kind.set_hexpand(true);
    m_kind.property_selected().signal_changed().connect([this] {
        if (m_filling || m_id.empty()) return;
        const auto n = m_kind.get_selected();
        if (n >= model::kAllKinds.size()) return;
        // Refused (a container that still has members): put the dropdown back.
        if (!model::verbs::set_kind(m_journal, m_map, m_id, model::kAllKinds[n])) {
            m_filling = true;
            if (const auto* i = m_map.idea(m_id))
                for (std::size_t k = 0; k < model::kAllKinds.size(); ++k)
                    if (model::kAllKinds[k] == i->kind) m_kind.set_selected(static_cast<guint>(k));
            m_filling = false;
        }
    });
    row->append(*kl);
    row->append(m_kind);
    box->append(*row);

    auto scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
    scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    scroll->set_min_content_height(90);
    scroll->set_max_content_height(220);
    scroll->set_propagate_natural_height(true);
    m_notes.set_name(name + ".notes");
    m_notes.set_wrap_mode(Gtk::WrapMode::WORD_CHAR);
    m_notes.set_left_margin(6);
    m_notes.set_right_margin(6);
    m_notes.set_top_margin(4);
    m_notes.set_bottom_margin(4);
    scroll->set_child(m_notes);
    box->append(*scroll);

    auto tip = Gtk::make_managed<Gtk::Label>("Notes show in the hint card.  Enter or click away to finish.");
    tip->add_css_class("dim-label");
    tip->set_xalign(0);
    tip->set_wrap(true);
    tip->set_max_width_chars(36);
    box->append(*tip);
    set_child(*box);
    signal_closed().connect(sigc::mem_fun(*this, &IdeaEditor::finish));
}

void IdeaEditor::open(const Uuid& id, const Gdk::Rectangle& at) {
    const auto* i = m_map.idea(id);
    if (!i) return;
    if (!m_id.empty() && m_id != id) finish();
    m_id = id;
    m_filling = true;
    m_title.set_text(i->title);
    m_notes.get_buffer()->set_text(i->notes);
    for (std::size_t k = 0; k < model::kAllKinds.size(); ++k)
        if (model::kAllKinds[k] == i->kind) m_kind.set_selected(static_cast<guint>(k));
    m_filling = false;
    set_pointing_to(at);
    popup();
    m_title.grab_focus();
    m_title.select_region(0, -1);
}

void IdeaEditor::forget() {
    m_id.clear();
    popdown();
}

void IdeaEditor::finish() {   // the popover closed: what was typed becomes steps
    const Uuid id = m_id;
    m_id.clear();
    if (!id.empty()) {
        if (const auto* i = m_map.idea(id)) {
            const std::string title = m_title.get_text();
            if (title != i->title) model::verbs::set_title(m_journal, m_map, id, title);
        }
        if (const auto* i = m_map.idea(id)) {
            const std::string notes = m_notes.get_buffer()->get_text();
            if (notes != i->notes) model::verbs::set_notes(m_journal, m_map, id, notes);
        }
    }
    m_done.emit();
}

}  // namespace noodle
