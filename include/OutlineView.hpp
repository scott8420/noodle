#pragma once
// OutlineView -- the map as an outline (M7, s011; R5.1). Gtk::ListView over a
// Gtk::TreeListModel, each row a Gtk::TreeExpander. The order is
// model::outline's: hop order from the focus, grouped by container (members
// first under their container). The shared half -- keys, editing, the
// selection, the filter bar -- is IdeaListView.
//
//   Left / Right   collapse / expand (Left on a closed row: to its parent)
//   the focus      its title in bold; ideas the focus cannot reach are dim
//
// Which rows are open is the view's own memory for this run (not saved, not a
// step): a row you closed stays closed across rebuilds; new rows open.
#include "IdeaListView.hpp"

#include <gtkmm/signallistitemfactory.h>
#include <gtkmm/treelistmodel.h>

#include <set>

namespace noodle {

class OutlineView : public IdeaListView {
public:
    OutlineView(model::Map& map, model::MapJournal& journal);

protected:
    void rebuild_model() override;
    model::Uuid id_at(guint pos) const override;
    void reveal(const model::Uuid& id) override;
    void scroll_to_pos(guint pos) override;

private:
    Glib::RefPtr<Gio::ListModel> children_of(const model::Uuid& id) const;
    Glib::RefPtr<Gtk::TreeListRow> row_of(const model::Uuid& id) const;
    bool on_arrow(guint keyval, guint keycode, Gdk::ModifierType state);
    void remember_open();

    Glib::RefPtr<Gtk::TreeListModel>         m_model;
    Glib::RefPtr<Gtk::SignalListItemFactory> m_factory;
    widgets::ListView                        m_list;
    std::set<model::Uuid>                    m_closed;   // rows the user closed (this run)
};

}  // namespace noodle
