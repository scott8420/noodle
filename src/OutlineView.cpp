#include "OutlineView.hpp"
#include "BlockPaint.hpp"

#include <gdk/gdkkeysyms.h>
#include <glibmm/markup.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/label.h>
#include <gtkmm/listitem.h>
#include <gtkmm/treeexpander.h>

#include <algorithm>

// OutlineView.cpp -- see the header. The list model is rebuilt from the
// outline on each refresh; the rows are recycled by the factory.

namespace noodle {

using model::Uuid;

namespace {

// One row's widgets. Recycled: bind() points it at an idea.
class OutlineRow : public Gtk::Box {
public:
    explicit OutlineRow(const model::Map& m) : Gtk::Box(Gtk::Orientation::HORIZONTAL, 8), m_map(m) {
        set_name("outline.row");
        add_css_class("outline-row");
        m_dot.set_content_width(16);
        m_dot.set_content_height(16);
        m_dot.set_valign(Gtk::Align::CENTER);
        m_dot.set_draw_func([this](const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) {
            const auto* i = m_map.idea(id);
            if (!i) return;
            const model::canvas::Rect b{1.5, 1.5, w - 3.0, h - 3.0};
            paint::shape_path(cr, i->shape, b);
            paint::set(cr, paint::kind_colour(*i), reached ? 0.95 : 0.45);
            cr->fill();
        });
        m_title.set_xalign(0);
        m_title.set_ellipsize(Pango::EllipsizeMode::END);
        m_notes.set_xalign(0);
        m_notes.set_hexpand(true);
        m_notes.set_ellipsize(Pango::EllipsizeMode::END);
        m_notes.add_css_class("dim-label");
        m_kind.add_css_class("dim-label");
        m_kind.add_css_class("caption");
        append(m_dot);
        append(m_title);
        append(m_notes);
        append(m_kind);
    }
    void fill(const model::outline::Tree& t) {
        const auto* i = m_map.idea(id);
        if (!i) return;
        reached = t.reached.contains(id) ? t.reached.at(id) : true;
        const std::string title = i->title.empty() ? "Untitled" : i->title;
        const bool focus = id == t.focus;
        m_title.set_markup(focus ? "<b>" + Glib::Markup::escape_text(title) + "</b>" : Glib::Markup::escape_text(title));
        if (reached) m_title.remove_css_class("dim-label"); else m_title.add_css_class("dim-label");
        std::string first = i->notes.substr(0, i->notes.find('\n'));
        m_notes.set_text(first);
        std::string kind(model::kind_name(i->kind));
        if (i->kind == model::Kind::Container) kind += " · " + std::to_string(m_map.members(id).size()) + " inside";
        m_kind.set_text(kind);
        std::string tip = focus ? "The focus: the outline reads out from here" :
                          !reached ? "Not threaded to the focus" : "";
        set_tooltip_text(tip);
        m_dot.queue_draw();
    }
    Uuid id;
    bool reached = true;

private:
    const model::Map& m_map;
    Gtk::DrawingArea  m_dot;
    Gtk::Label        m_title, m_notes, m_kind;
};

Glib::RefPtr<IdeaItem> item_of(const Glib::RefPtr<Glib::ObjectBase>& o) {
    if (auto row = std::dynamic_pointer_cast<Gtk::TreeListRow>(o)) return std::dynamic_pointer_cast<IdeaItem>(row->get_item());
    return std::dynamic_pointer_cast<IdeaItem>(o);
}

}  // namespace

OutlineView::OutlineView(model::Map& map, model::MapJournal& journal)
    : IdeaListView(map, journal, "outline", model::views::kOutline),
      m_factory(Gtk::SignalListItemFactory::create()),
      m_list("outline.list") {
    m_factory->signal_setup().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        auto* ex = Gtk::make_managed<Gtk::TreeExpander>();
        ex->set_child(*Gtk::make_managed<OutlineRow>(m_map));
        li->set_child(*ex);
    });
    m_factory->signal_bind().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        auto* ex = dynamic_cast<Gtk::TreeExpander*>(li->get_child());
        auto row = std::dynamic_pointer_cast<Gtk::TreeListRow>(li->get_item());
        if (!ex || !row) return;
        ex->set_list_row(row);
        auto* r = dynamic_cast<OutlineRow*>(ex->get_child());
        auto item = item_of(row);
        if (!r || !item) return;
        r->id = item->id();
        r->fill(m_tree);
        m_rows[r->id] = ex;
    });
    m_factory->signal_unbind().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        auto* ex = dynamic_cast<Gtk::TreeExpander*>(li->get_child());
        if (!ex) return;
        if (auto* r = dynamic_cast<OutlineRow*>(ex->get_child())) {
            if (auto it = m_rows.find(r->id); it != m_rows.end() && it->second == ex) m_rows.erase(it);
        }
        ex->set_list_row({});
    });

    m_model = Gtk::TreeListModel::create(Gio::ListStore<IdeaItem>::create(),
                                         [this](const Glib::RefPtr<Glib::ObjectBase>& o) {
                                             auto item = item_of(o);
                                             return item ? children_of(item->id()) : Glib::RefPtr<Gio::ListModel>{};
                                         },
                                         false, true);
    auto sel = Gtk::MultiSelection::create(m_model);
    m_list.set_model(sel);
    m_list.set_factory(m_factory);
    m_list.add_css_class("navigation-sidebar");
    m_list.signal_activate().connect([this](guint pos) { activate_pos(pos); });
    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect(sigc::mem_fun(*this, &OutlineView::on_arrow), false);
    m_list.add_controller(keys);
    set_list(m_list, sel);
}

Glib::RefPtr<Gio::ListModel> OutlineView::children_of(const Uuid& id) const {
    auto it = m_tree.kids.find(id);
    if (it == m_tree.kids.end() || it->second.empty()) return {};
    auto store = Gio::ListStore<IdeaItem>::create();
    for (const Uuid& k : it->second) store->append(IdeaItem::create(k));
    return store;
}

void OutlineView::remember_open() {
    if (!m_model) return;
    for (guint p = 0; p < m_model->get_n_items(); ++p) {
        auto row = m_model->get_row(p);
        auto item = row ? item_of(row) : nullptr;
        if (!item || !row->is_expandable()) continue;
        if (row->get_expanded()) m_closed.erase(item->id());
        else m_closed.insert(item->id());
    }
}

void OutlineView::rebuild_model() {
    remember_open();
    auto roots = Gio::ListStore<IdeaItem>::create();
    for (const Uuid& r : m_tree.kids[""]) roots->append(IdeaItem::create(r));
    m_model = Gtk::TreeListModel::create(roots,
                                         [this](const Glib::RefPtr<Glib::ObjectBase>& o) {
                                             auto item = item_of(o);
                                             return item ? children_of(item->id()) : Glib::RefPtr<Gio::ListModel>{};
                                         },
                                         false, true);
    for (guint p = 0; p < m_model->get_n_items(); ++p) {
        auto row = m_model->get_row(p);
        auto item = row ? item_of(row) : nullptr;
        if (item && row->is_expandable() && m_closed.contains(item->id())) row->set_expanded(false);
    }
    std::erase_if(m_closed, [this](const Uuid& id) { return !m_map.idea(id); });
    m_sel->set_model(m_model);
}

Uuid OutlineView::id_at(guint pos) const {
    if (!m_model || pos >= m_model->get_n_items()) return {};
    auto item = item_of(m_model->get_row(pos));
    return item ? item->id() : Uuid{};
}

Glib::RefPtr<Gtk::TreeListRow> OutlineView::row_of(const Uuid& id) const {
    for (guint p = 0; m_model && p < m_model->get_n_items(); ++p) {
        auto row = m_model->get_row(p);
        if (auto item = row ? item_of(row) : nullptr; item && item->id() == id) return row;
    }
    return {};
}

void OutlineView::reveal(const Uuid& id) {
    std::vector<Uuid> chain;
    for (auto it = m_tree.parent.find(id); it != m_tree.parent.end() && !it->second.empty() && chain.size() < 1024;
         it = m_tree.parent.find(it->second))
        chain.push_back(it->second);
    std::reverse(chain.begin(), chain.end());
    for (const Uuid& a : chain) {
        m_closed.erase(a);
        if (auto row = row_of(a); row && !row->get_expanded()) row->set_expanded(true);
    }
}

void OutlineView::scroll_to_pos(guint pos) {
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_list_view_scroll_to(m_list.gobj(), pos, GTK_LIST_SCROLL_FOCUS, nullptr);
#else
    (void)pos;
#endif
}

bool OutlineView::on_arrow(guint keyval, guint, Gdk::ModifierType state) {
    if ((state & (Gdk::ModifierType::CONTROL_MASK | Gdk::ModifierType::SHIFT_MASK | Gdk::ModifierType::ALT_MASK)) !=
        Gdk::ModifierType{})
        return false;
    if (keyval != GDK_KEY_Left && keyval != GDK_KEY_Right) return false;
    const auto sel = selected();
    if (sel.empty()) return false;
    auto row = row_of(sel.front());
    if (!row) return false;
    if (keyval == GDK_KEY_Right) {
        if (row->is_expandable() && !row->get_expanded()) row->set_expanded(true);
        return true;
    }
    if (row->is_expandable() && row->get_expanded()) { row->set_expanded(false); return true; }
    if (auto p = m_tree.parent.find(sel.front()); p != m_tree.parent.end() && !p->second.empty()) {
        apply_keys({model::key::idea(p->second)});
    }
    return true;
}

}  // namespace noodle
