#pragma once
// IdeaListView -- what the Outline and the Board share (M7, s011). A split
// class across three files, one header each for the two leaves:
//
//   IdeaListView.cpp  -- this base: the map's reading (model::outline), the
//                        selection as store keys, the keys (Enter, F2, Tab, N,
//                        Delete, Esc), the shared IdeaEditor, the filter bar
//   OutlineView.cpp   -- Gtk::ListView + TreeListModel + TreeExpander
//   BoardView.cpp     -- Gtk::GridView of cards (image, or the block's face)
//
// The rules they keep (docs/outline-board-filters.md):
//   * A READING, never a store: rows are rebuilt from model::outline::build
//     on every map change (coalesced, and only while shown). Nothing about the
//     list -- expanded rows, scroll -- is a step or is saved.
//   * Every write is one call into model::verbs (the journal's one door);
//     the editor is the canvas's own (IdeaEditor).
//   * Keys match the other views: Enter brings the selected idea to the centre
//     (the focus, as Space's Enter does), double-click / F2 edits (as the
//     canvas's double-click), Tab grows a new idea off the selection, N a new
//     idea on its own, Delete deletes, Esc clears the selection.
//   * Each view has its own filter (R5.1); a bar on top says what it hides and
//     puts it back in one click.
#include "widgets/Widgets.hpp"
#include "IdeaEditor.hpp"
#include "model/Map.hpp"
#include "model/Outline.hpp"

#include <giomm/liststore.h>
#include <glibmm/object.h>
#include <gtkmm/multiselection.h>
#include <sigc++/signal.h>

#include <map>
#include <string>
#include <vector>

namespace noodle {

// One idea in a Gio::ListStore: its id, nothing else (the row reads the map).
class IdeaItem : public Glib::Object {
public:
    static Glib::RefPtr<IdeaItem> create(const model::Uuid& id) { return Glib::make_refptr_for_instance(new IdeaItem(id)); }
    const model::Uuid& id() const { return m_id; }
protected:
    explicit IdeaItem(model::Uuid id) : m_id(std::move(id)) {}
private:
    model::Uuid m_id;
};

class IdeaListView : public widgets::Box {
public:
    // `name` is the widget name stem ("outline", "board"); `view` the map's
    // ViewId whose filter this view reads.
    IdeaListView(model::Map& map, model::MapJournal& journal, const std::string& name, model::ViewId view);
    ~IdeaListView() override;

    void set_active(bool shown);                          // category: lifecycle: the Shell shows / hides it
    void map_changed();                                   // category: lifecycle: a write (or a filter / focus change)
    void map_replaced();                                  // category: lifecycle: a new document
    std::vector<std::string> selection_keys() const;      // category: selection: "i:<uuid>"
    void apply_keys(const std::vector<std::string>& k);   // category: selection: undo / redo / a view switch
    const model::ViewId& view_id() const { return m_view; }
    void grab_list_focus();                               // category: lifecycle: the keyboard to the list
    // Enter: the Shell makes it the focus everywhere (Space's wormhole).
    sigc::signal<void(model::Uuid)>& signal_refocus() { return m_refocus; }
    // The filter bar's "Show all": the Shell clears this view's filter.
    sigc::signal<void()>& signal_show_all() { return m_show_all; }

protected:
    // ── the leaves fill these ───────────────────────────────────────────────
    virtual void rebuild_model() = 0;                     // from m_tree: the GTK list model
    virtual model::Uuid id_at(guint pos) const = 0;       // the selection model's item -> idea
    virtual void reveal(const model::Uuid&) {}            // make its row exist (the Outline expands parents)
    virtual void scroll_to_pos(guint pos) = 0;
    void set_list(Gtk::Widget& list, Glib::RefPtr<Gtk::MultiSelection> sel);   // category: lifecycle: the leaf's view

    // Bound rows (the leaves keep it in step in bind / unbind): to point the editor.
    std::map<model::Uuid, Gtk::Widget*> m_rows;

    model::Map&            m_map;
    model::MapJournal&     m_journal;
    model::ViewId          m_view;
    model::outline::Tree   m_tree;
    Glib::RefPtr<Gtk::MultiSelection> m_sel;

    void activate_pos(guint pos);                         // category: input: double-click -> edit
    std::vector<model::Uuid> selected() const;            // category: selection: in list order

private:
    void refresh();                                       // category: lifecycle: rebuild + keep the selection
    void update_bar();                                    // category: lifecycle: the filter bar
    bool on_key(guint keyval, guint keycode, Gdk::ModifierType state);   // category: input
    void select_ids(const std::vector<model::Uuid>& ids); // category: selection
    void edit(const model::Uuid& id);                     // category: edit: the shared IdeaEditor
    void add_linked();                                    // category: edit: Tab
    void add_free();                                      // category: edit: N
    void delete_selected();                               // category: edit: Delete
    void after_add(const model::Uuid& id);                // category: edit: select it, open the editor

    std::string        m_name;
    IdeaEditor         m_editor;
    widgets::Box       m_bar;          // "Hiding Parts and Embellishments -- 6 ideas.  [Show all]"
    widgets::Label     m_bar_text;
    widgets::Button    m_bar_button;
    widgets::ScrolledWindow m_scroll;
    widgets::Label     m_empty;        // "Nothing to show" (an empty map, or all filtered away)
    bool               m_active = false;
    bool               m_stale = true;
    sigc::connection   m_idle;
    sigc::signal<void(model::Uuid)> m_refocus;
    sigc::signal<void()> m_show_all;
};

}  // namespace noodle
