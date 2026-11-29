#include "IdeaListView.hpp"
#include "Log.hpp"
#include "model/Verbs.hpp"

#include <glibmm/main.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gdk/gdkkeysyms.h>

#include <algorithm>
#include <set>

// IdeaListView.cpp -- the Outline's and the Board's shared half (index:
// IdeaListView.hpp). The leaves own the GTK list; this owns what happens to it.

namespace noodle {

using model::Uuid;

IdeaListView::IdeaListView(model::Map& map, model::MapJournal& journal, const std::string& name, model::ViewId view)
    : widgets::Box(name, Gtk::Orientation::VERTICAL, 0),
      m_map(map), m_journal(journal), m_view(std::move(view)), m_name(name),
      m_editor(map, journal, name + ".editor"),
      m_bar(name + ".filter_bar", Gtk::Orientation::HORIZONTAL, 8),
      m_bar_text(name + ".filter_text"),
      m_bar_button(name + ".filter_show_all"),
      m_scroll(name + ".scroll"),
      m_empty(name + ".empty") {
    add_css_class("idea-list");
    set_hexpand(true);
    set_vexpand(true);
    set_focusable(false);

    // The filter bar: what this view hides, and the way back.
    m_bar.add_css_class("filter-bar");
    m_bar_text.set_xalign(0);
    m_bar_text.set_hexpand(true);
    m_bar_text.set_wrap(true);
    m_bar_button.set_label("Show all");
    m_bar_button.add_css_class("flat");
    m_bar_button.signal_clicked().connect([this] { m_show_all.emit(); });
    m_bar.append(m_bar_text);
    m_bar.append(m_bar_button);
    m_bar.set_visible(false);
    append(m_bar);

    m_scroll.set_vexpand(true);
    m_scroll.set_hexpand(true);
    m_scroll.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    append(m_scroll);

    m_empty.set_vexpand(true);
    m_empty.set_valign(Gtk::Align::CENTER);
    m_empty.add_css_class("dim-label");
    m_empty.set_visible(false);
    append(m_empty);

    m_editor.set_parent(*this);
    m_editor.signal_done().connect([this] { grab_list_focus(); });

    // Capture phase: the list's own Return / Tab never see the ones we use.
    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect(sigc::mem_fun(*this, &IdeaListView::on_key), false);
    add_controller(keys);
}

IdeaListView::~IdeaListView() {
    m_idle.disconnect();
    m_editor.unparent();
}

void IdeaListView::set_list(Gtk::Widget& list, Glib::RefPtr<Gtk::MultiSelection> sel) {
    m_scroll.set_child(list);
    m_sel = std::move(sel);
}

// ── lifecycle ───────────────────────────────────────────────────────────────

void IdeaListView::set_active(bool shown) {
    m_active = shown;
    if (shown && m_stale) refresh();
}

void IdeaListView::map_changed() {
    m_stale = true;
    if (!m_active || m_idle.connected()) return;
    // Coalesced: a burst of writes (typing, a gesture) is one rebuild.
    m_idle = Glib::signal_idle().connect([this] { refresh(); return false; });
}

void IdeaListView::map_replaced() {
    m_editor.forget();
    m_stale = true;
    if (m_active) refresh();
    if (m_sel) m_sel->unselect_all();
}

void IdeaListView::refresh() {
    m_idle.disconnect();
    if (!m_editor.idea().empty() && !m_map.idea(m_editor.idea())) m_editor.forget();
    const auto keep = selection_keys();
    m_tree = model::outline::build(m_map, m_view);
    rebuild_model();
    m_stale = false;
    apply_keys(keep);
    update_bar();
    const bool none = m_tree.order().empty();
    m_scroll.set_visible(!none);
    m_empty.set_visible(none);
    m_empty.set_text(m_map.idea_count() == 0 ? "An empty map. Press N for a new idea."
                                             : "The filter hides every idea here.");
}

void IdeaListView::update_bar() {
    const auto& f = m_map.view(m_view).filter;
    const int n = model::outline::hidden_count(m_map, m_view);
    m_bar.set_visible(!f.hidden.empty());
    if (f.hidden.empty()) return;
    std::string kinds;
    std::size_t k = 0;
    for (model::Kind x : f.hidden) {
        std::string s(model::kind_name(x));
        s[0] = char(std::toupper((unsigned char)s[0]));
        kinds += (k == 0 ? "" : (k + 1 == f.hidden.size() ? " and " : ", ")) + s + "s";
        ++k;
    }
    m_bar_text.set_text("Hiding " + kinds + " -- " + std::to_string(n) + (n == 1 ? " idea" : " ideas") + " not shown.");
}

void IdeaListView::grab_list_focus() {
    if (auto* c = m_scroll.get_child()) c->grab_focus();
}

// ── selection ───────────────────────────────────────────────────────────────

std::vector<Uuid> IdeaListView::selected() const {
    std::vector<Uuid> out;
    if (!m_sel) return out;
    const auto bits = m_sel->get_selection();
    const auto n = bits->get_size();
    for (guint64 k = 0; k < n; ++k) {
        const Uuid id = id_at(bits->get_nth(guint(k)));
        if (!id.empty()) out.push_back(id);
    }
    return out;
}

std::vector<std::string> IdeaListView::selection_keys() const {
    std::vector<std::string> k;
    for (const auto& id : selected()) k.push_back(model::key::idea(id));
    return k;
}

void IdeaListView::apply_keys(const std::vector<std::string>& keys) {
    std::vector<Uuid> ids;
    for (const auto& k : keys)
        if (k.rfind("i:", 0) == 0 && m_map.idea(k.substr(2))) ids.push_back(k.substr(2));
    if (m_stale && m_active) refresh();
    select_ids(ids);
}

void IdeaListView::select_ids(const std::vector<Uuid>& ids) {
    if (!m_sel) return;
    for (const auto& id : ids) reveal(id);
    const std::set<Uuid> want(ids.begin(), ids.end());
    m_sel->unselect_all();
    bool first = true;
    for (guint p = 0; p < m_sel->get_n_items(); ++p) {
        if (!want.contains(id_at(p))) continue;
        m_sel->select_item(p, false);
        if (first && m_active) scroll_to_pos(p);
        first = false;
    }
}

// ── input ───────────────────────────────────────────────────────────────────

bool IdeaListView::on_key(guint keyval, guint, Gdk::ModifierType state) {
    if (m_editor.editing()) return false;
    const auto mods = state & (Gdk::ModifierType::CONTROL_MASK | Gdk::ModifierType::ALT_MASK |
                               Gdk::ModifierType::SHIFT_MASK | Gdk::ModifierType::SUPER_MASK);
    const bool plain = mods == Gdk::ModifierType{};
    const auto sel = selected();
    switch (keyval) {
        case GDK_KEY_Return:
        case GDK_KEY_KP_Enter:
            if (!plain || sel.empty()) return false;
            m_refocus.emit(sel.front());
            return true;
        case GDK_KEY_F2:
            if (sel.size() == 1) edit(sel.front());
            return true;
        case GDK_KEY_Tab:
            if (!plain) return false;
            add_linked();
            return true;
        case GDK_KEY_n:
        case GDK_KEY_N:
            if (!plain && mods != Gdk::ModifierType::SHIFT_MASK) return false;
            add_free();
            return true;
        case GDK_KEY_Delete:
        case GDK_KEY_KP_Delete:
            if (!plain) return false;
            delete_selected();
            return true;
        case GDK_KEY_Escape:
            if (!m_sel || sel.empty()) return false;
            m_sel->unselect_all();
            return true;
        default:
            return false;
    }
}

void IdeaListView::activate_pos(guint pos) {
    const Uuid id = id_at(pos);
    if (!id.empty()) edit(id);
}

// ── edits ───────────────────────────────────────────────────────────────────

void IdeaListView::edit(const Uuid& id) {
    if (!m_map.idea(id)) return;
    if (m_stale) refresh();
    reveal(id);
    for (guint p = 0; m_sel && p < m_sel->get_n_items(); ++p)
        if (id_at(p) == id) { scroll_to_pos(p); break; }
    // The row exists once the list has laid out after the scroll: point then.
    Glib::signal_timeout().connect_once([this, id] {
        if (!m_map.idea(id)) return;
        Gdk::Rectangle at(16, 8, std::max(1, get_width() - 32), 24);
        if (auto it = m_rows.find(id); it != m_rows.end() && it->second && it->second->get_mapped()) {
            double x = 0, y = 0;
            if (it->second->translate_coordinates(*this, 0, 0, x, y))
                at = Gdk::Rectangle(int(x), int(y), std::max(1, it->second->get_width()), std::max(1, it->second->get_height()));
        }
        m_editor.open(id, at);
    }, 60);
}

void IdeaListView::after_add(const Uuid& id) {
    refresh();
    if (!m_tree.shows(id)) {
        // Its guessed kind is one this view's filter hides: say so, or it
        // would seem to vanish. The editor still opens on it.
        if (const auto* i = m_map.idea(id)) {
            std::string k(model::kind_name(i->kind));
            m_bar_text.set_text("The new idea is " + std::string(k[0] == 'e' ? "an " : "a ") + k +
                                " -- this view's filter hides it. Show all to see it.");
            m_bar.set_visible(true);
        }
    }
    select_ids({id});
    m_journal.reselect(selection_keys());
    edit(id);
    if (auto lg = log::get(log::Area::Shell)) lg->info("{}: {}", m_name, m_journal.undo_label());
}

void IdeaListView::add_linked() {
    const auto sel = selected();
    if (sel.empty()) { add_free(); return; }
    const Uuid id = model::verbs::add_idea(m_journal, m_map, {.title = "New idea", .from = sel.front()});
    if (!id.empty()) after_add(id);
}

void IdeaListView::add_free() {
    const Uuid id = model::verbs::add_idea(m_journal, m_map, {.title = "New idea"});
    if (!id.empty()) after_add(id);
}

void IdeaListView::delete_selected() {
    const auto sel = selected();
    if (sel.empty()) return;
    // The row after the last one deleted takes the selection (as the canvas's
    // Delete leaves you somewhere to stand).
    Uuid next;
    {
        const auto order = m_tree.order();
        const std::set<Uuid> gone(sel.begin(), sel.end());
        auto last = std::find(order.begin(), order.end(), sel.back());
        for (auto it = last; it != order.end(); ++it) if (!gone.contains(*it)) { next = *it; break; }
        if (next.empty())
            for (auto it = order.begin(); it != order.end(); ++it) if (!gone.contains(*it)) next = *it;
    }
    if (!model::verbs::delete_ideas(m_journal, m_map, sel)) return;
    refresh();
    if (!next.empty() && m_map.idea(next)) select_ids({next});
}

}  // namespace noodle
