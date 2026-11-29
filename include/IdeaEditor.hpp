#pragma once
// IdeaEditor -- the edit popover (title, kind, notes), one class for both views
// (s008). It was CanvasView's own (s003); M6 brings editing to the Space view,
// so it moved here and each view owns one (a popover has one parent).
//
//   open(id, at)   fill it from the idea and pop up pointing at `at` (the
//                  idea's box on screen, in the parent's px)
//   finish         when it closes (Enter, Esc, a click away): what was typed
//                  becomes steps -- set_title / set_notes, each its own verb;
//                  the kind applies at once (set_kind) and is put back if
//                  refused (a container that still has members)
//   forget()       the idea is gone (deleted, a new map): close, apply nothing
//
// Every write is one call into model::verbs (the journal's one door).
#include "model/Map.hpp"

#include <gtkmm/dropdown.h>
#include <gtkmm/entry.h>
#include <gtkmm/popover.h>
#include <gtkmm/textview.h>
#include <sigc++/signal.h>

#include <string>

namespace noodle {

class IdeaEditor : public Gtk::Popover {
public:
    // `name` is the widget name stem: "canvas.editor", "space.editor".
    IdeaEditor(model::Map& map, model::MapJournal& journal, const std::string& name);

    void open(const model::Uuid& id, const Gdk::Rectangle& at);   // category: edit
    void forget();                                                // category: edit: close, apply nothing
    bool editing() const { return get_visible(); }
    const model::Uuid& idea() const { return m_id; }
    sigc::signal<void()>& signal_done() { return m_done; }       // closed: the view takes the keyboard back

private:
    void finish();

    model::Map&        m_map;
    model::MapJournal& m_journal;
    Gtk::Entry         m_title;
    Gtk::DropDown      m_kind;
    Gtk::TextView      m_notes;
    model::Uuid        m_id;
    bool               m_filling = false;
    sigc::signal<void()> m_done;
};

}  // namespace noodle
