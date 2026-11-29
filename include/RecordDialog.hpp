#pragma once
// RecordDialog -- s013 (M9): the fly-through's progress. Modal over the
// window while SpaceView films the tour (so nothing changes the map
// mid-video): a bar, "Frame 120 of 870", Cancel. It reads the view's progress
// on a timer -- never from inside the GL render (a label changed there trips
// "snapshot without allocation", s009). The Shell owns it (unique_ptr, the
// AboutWindow lifetime stone) and drops it when the view says it is done.
#include "widgets/Widgets.hpp"

#include <gtkmm/window.h>
#include <sigc++/connection.h>

namespace noodle {

class SpaceView;

class RecordDialog : public Gtk::Window {
public:
    RecordDialog(Gtk::Window& parent, SpaceView& space, const std::string& file_name);
    ~RecordDialog() override;

private:
    void refresh();

    SpaceView&            m_space;
    widgets::Box          m_page;
    widgets::Label        m_heading;
    widgets::ProgressBar  m_bar;
    widgets::Label        m_status;
    widgets::Button       m_cancel;
    sigc::connection      m_timer;
};

}  // namespace noodle
