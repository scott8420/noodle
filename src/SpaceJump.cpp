#include "SpaceJump.hpp"
#include "model/SpaceNav.hpp"
#include "Log.hpp"

#include <glibmm/markup.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/label.h>

// SpaceJump.cpp -- see the header.

namespace noodle {

namespace {
constexpr std::size_t kShown = 8;
}

SpaceJump::SpaceJump(const model::Map& map) : m_map(map), m_box(Gtk::Orientation::VERTICAL, 6) {
    set_name("space.jump");
    set_has_arrow(false);
    set_position(Gtk::PositionType::BOTTOM);
    set_autohide(true);
    m_entry.set_name("space.jump.entry");
    m_entry.set_placeholder_text("Jump to an idea…");
    m_entry.set_size_request(300, -1);
    m_list.set_name("space.jump.list");
    m_list.set_selection_mode(Gtk::SelectionMode::SINGLE);
    m_list.set_activate_on_single_click(true);
    m_list.add_css_class("navigation-sidebar");
    for (std::size_t k = 0; k < kShown; ++k) {
        auto* l = Gtk::make_managed<Gtk::Label>();
        l->set_xalign(0);
        l->set_ellipsize(Pango::EllipsizeMode::END);   // the popover never changes size while up
        l->set_width_chars(36);
        l->set_max_width_chars(36);
        m_list.append(*l);
        m_rows.push_back(l);
    }
    m_box.set_margin(6);
    m_box.append(m_entry);
    m_box.append(m_list);
    set_child(m_box);

    m_entry.signal_search_changed().connect(sigc::mem_fun(*this, &SpaceJump::refill));
    m_entry.signal_activate().connect([this] { pick(-1); });
    m_entry.signal_stop_search().connect([this] { popdown(); });
    m_list.signal_row_activated().connect([this](Gtk::ListBoxRow* r) { if (r) pick(r->get_index()); });
    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect([this](guint k, guint, Gdk::ModifierType) {
        if (k == GDK_KEY_Down) { move(1); return true; }
        if (k == GDK_KEY_Up)   { move(-1); return true; }
        return false;
    }, false);
    m_entry.add_controller(keys);
}

void SpaceJump::open(int view_width) {
    set_pointing_to(Gdk::Rectangle(view_width / 2, 6, 1, 1));
    m_entry.set_text("");
    refill();
    popup();
    m_entry.grab_focus();
}

void SpaceJump::refill() {
    m_ids = model::space::find(m_map, std::string(m_entry.get_text()), kShown);
    for (std::size_t k = 0; k < m_rows.size(); ++k) {
        auto* row = m_list.get_row_at_index(int(k));
        const auto* i = k < m_ids.size() ? m_map.idea(m_ids[k]) : nullptr;
        if (row) {
            row->set_activatable(i != nullptr);
            row->set_selectable(i != nullptr);
        }
        if (!i) {
            m_rows[k]->set_markup(k == 0 ? "<span alpha=\"60%\">No idea by that name</span>" : "");
            continue;
        }
        std::string sub(model::kind_name(i->kind));
        if (const auto* c = m_map.idea(i->container)) sub += "  ·  in " + (c->title.empty() ? std::string("Untitled") : c->title);
        m_rows[k]->set_markup("<b>" + Glib::Markup::escape_text(i->title.empty() ? "Untitled" : i->title) +
                      "</b>   <span alpha=\"60%\" size=\"small\">" + Glib::Markup::escape_text(sub) + "</span>");
    }
    if (auto* r = m_list.get_row_at_index(0)) m_list.select_row(*r);
    if (m_ids.empty()) m_list.unselect_all();
    if (auto lg = log::get(log::Area::Space)) lg->debug("jump: '{}' -> {} match(es)", std::string(m_entry.get_text()), m_ids.size());
}

void SpaceJump::move(int by) {
    if (m_ids.empty()) return;
    auto* cur = m_list.get_selected_row();
    int at = cur ? cur->get_index() + by : 0;
    at = std::clamp(at, 0, int(m_ids.size()) - 1);
    if (auto* r = m_list.get_row_at_index(at)) m_list.select_row(*r);
}

void SpaceJump::pick(int row) {
    if (row < 0)
        if (auto* cur = m_list.get_selected_row()) row = cur->get_index();
    if (row < 0) row = 0;
    if (row >= int(m_ids.size())) return;
    const model::Uuid id = m_ids[row];
    popdown();
    m_picked.emit(id);
}

}  // namespace noodle
