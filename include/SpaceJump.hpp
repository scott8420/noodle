#pragma once
// SpaceJump -- "jump to an idea" in Space (s009): a popover at the top centre
// of the view with a search entry and the best matches (model::space::find).
//
//   type        the list narrows: title exact, title start, a word start,
//               inside the title, inside the notes
//   Up / Down   move in the list;  Enter  go to the highlighted one (the top
//   one if none);  a click goes too;  Esc  close, nothing happens
//
// Picking one emits signal_picked(id); the view flies there and anchors.
#include "model/Map.hpp"

#include <gtkmm/box.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/popover.h>
#include <gtkmm/searchentry.h>
#include <sigc++/signal.h>

#include <vector>

namespace noodle {

class SpaceJump : public Gtk::Popover {
public:
    explicit SpaceJump(const model::Map& map);
    void open(int view_width);                           // category: jump: at the top centre, empty, focused
    sigc::signal<void(const model::Uuid&)>& signal_picked() { return m_picked; }

private:
    void refill();                                       // category: jump: the entry changed
    void pick(int row);                                  // category: jump: -1 = the highlighted, else the top
    void move(int by);                                   // category: jump: Up / Down

    const model::Map&        m_map;
    Gtk::Box                 m_box;
    Gtk::SearchEntry         m_entry;
    Gtk::ListBox             m_list;
    std::vector<model::Uuid> m_ids;
    std::vector<Gtk::Label*> m_rows;   // made once, relabelled, never removed or hidden: the
                                       // popover keeps one size (shrinking it while up closed it
                                       // under Xvfb, s009 -- and a list that jumps is worse anyway)
    sigc::signal<void(const model::Uuid&)> m_picked;
};

}  // namespace noodle
