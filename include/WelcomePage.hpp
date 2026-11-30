#pragma once
// WelcomePage -- s016: what the window shows when no map is open (File >
// Close Map). Centred on the theme's background over the views: the app
// icon, "No map open", New Map / Open... / Open Example, and the recent maps
// (the same list and labels as File > Open Recent). The Shell wires the four
// callbacks to its own verbs, so every rule ("Save changes?", a gone recent
// is pruned) stays where it is.
#include "widgets/Widgets.hpp"

#include <functional>
#include <string>
#include <vector>

namespace noodle {

class WelcomePage : public widgets::Box {
public:
    explicit WelcomePage(std::string_view name);

    // `paths` most recent first; `labels` from core::recents_labels.
    void set_recents(const std::vector<std::string>& paths, const std::vector<std::string>& labels);
    void focus_first();   // keyboard on New Map (or the newest recent)

    std::function<void()>                   on_new, on_open, on_example;
    std::function<void(const std::string&)> on_recent;

private:
    widgets::Box   m_column;
    widgets::Label m_recent_title;
    widgets::Box   m_recent_list;
    widgets::Button m_new;
};

}  // namespace noodle
