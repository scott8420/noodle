#pragma once
// BoardView -- the map as a board of cards (M7, s011; R5.1 "Board (image
// grid)"). Gtk::GridView over a Gio::ListStore of ideas in the outline's
// order (depth first, so a branch stays together). Each card is the idea's
// image if it has one (cropped to fill), else its block as the canvas draws
// it; under it the kind, the container and the thread count. The shared half
// -- keys, editing, the selection, the filter bar -- is IdeaListView.
#include "IdeaListView.hpp"

#include <gtkmm/signallistitemfactory.h>

#include <filesystem>
#include <functional>

namespace noodle {

class BoardView : public IdeaListView {
public:
    BoardView(model::Map& map, model::MapJournal& journal);
    // Where the map's bundle is (images are relative to it); empty = unsaved.
    void set_bundle_source(std::function<std::filesystem::path()> f) { m_bundle = std::move(f); }

protected:
    void rebuild_model() override;
    model::Uuid id_at(guint pos) const override;
    void scroll_to_pos(guint pos) override;

private:
    Glib::RefPtr<Gio::ListStore<IdeaItem>>   m_store;
    Glib::RefPtr<Gtk::SignalListItemFactory> m_factory;
    widgets::GridView                        m_grid;
    std::function<std::filesystem::path()>   m_bundle;
};

}  // namespace noodle
