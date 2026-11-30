#include "IdeaEditor.hpp"
#include "ImageStore.hpp"
#include "Log.hpp"
#include "model/Verbs.hpp"
#include "model/io/Bundle.hpp"

#include <giomm/liststore.h>
#include <gtkmm/alertdialog.h>
#include <gtkmm/filedialog.h>
#include <gtkmm/filefilter.h>
#include <gtkmm/filelauncher.h>
#include <gtkmm/window.h>

#include <gtkmm/box.h>
#include <gtkmm/label.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/stringlist.h>

#include <vector>

// IdeaEditor.cpp -- see the header. The body is CanvasView's s003 popover,
// moved, unchanged in what it shows and what it writes.

namespace noodle {

using model::Uuid;

IdeaEditor::IdeaEditor(model::Map& map, model::MapJournal& journal, const std::string& name)
    : m_map(map), m_journal(journal) {
    set_name(name);
    set_autohide(true);
    set_position(Gtk::PositionType::BOTTOM);

    auto box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 6);
    box->set_margin(6);
    m_title.set_name(name + ".title");
    m_title.set_width_chars(28);
    m_title.set_placeholder_text("Title");
    m_title.signal_activate().connect([this] { popdown(); });
    box->append(m_title);

    auto row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    auto kl = Gtk::make_managed<Gtk::Label>("Kind");
    kl->add_css_class("dim-label");
    std::vector<Glib::ustring> kinds;
    for (auto k : model::kAllKinds) kinds.emplace_back(std::string(model::kind_name(k)));
    m_kind.set_name(name + ".kind");
    m_kind.set_model(Gtk::StringList::create(kinds));
    m_kind.set_hexpand(true);
    m_kind.property_selected().signal_changed().connect([this] {
        if (m_filling || m_id.empty()) return;
        const auto n = m_kind.get_selected();
        if (n >= model::kAllKinds.size()) return;
        // Refused (a container that still has members): put the dropdown back.
        if (!model::verbs::set_kind(m_journal, m_map, m_id, model::kAllKinds[n])) {
            m_filling = true;
            if (const auto* i = m_map.idea(m_id))
                for (std::size_t k = 0; k < model::kAllKinds.size(); ++k)
                    if (model::kAllKinds[k] == i->kind) m_kind.set_selected(static_cast<guint>(k));
            m_filling = false;
        }
    });
    row->append(*kl);
    row->append(m_kind);
    box->append(*row);

    // s014: the picture row -- preview, what it is, Choose / Remove / View.
    auto prow = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    m_pic.set_name(name + ".picture");
    m_pic.set_pixel_size(48);
    m_pic_label.set_name(name + ".picture-label");
    m_pic_label.add_css_class("dim-label");
    m_pic_label.set_xalign(0);
    m_pic_label.set_hexpand(true);
    m_pic_label.set_ellipsize(Pango::EllipsizeMode::END);
    m_pic_label.set_max_width_chars(14);
    m_pic_choose.set_name(name + ".picture-choose");
    m_pic_choose.set_label("Choose\u2026");
    m_pic_choose.set_tooltip_text("Choose a picture for this idea (PNG, JPEG, WebP, SVG ...)");
    m_pic_choose.signal_clicked().connect(sigc::mem_fun(*this, &IdeaEditor::choose_picture));
    m_pic_view.set_name(name + ".picture-view");
    m_pic_view.set_icon_name("zoom-in-symbolic");
    m_pic_view.set_tooltip_text("View the picture full size");
    m_pic_view.add_css_class("flat");
    m_pic_view.signal_clicked().connect([this] {
        const auto* i = m_map.idea(m_id);
        if (!i) return;
        const auto f = images().file(*i);
        if (f.empty()) return;
        auto* win = dynamic_cast<Gtk::Window*>(get_root());
        if (!win) return;
        auto launcher = Gtk::FileLauncher::create(Gio::File::create_for_path(f.string()));
        popdown();
        launcher->launch(*win, [launcher](const Glib::RefPtr<Gio::AsyncResult>& r) {
            try { launcher->launch_finish(r); }
            catch (const Glib::Error& e) { if (auto lg = log::get(log::Area::Io)) lg->warn("view picture: {}", e.what()); }
        });
    });
    m_pic_remove.set_name(name + ".picture-remove");
    m_pic_remove.set_icon_name("user-trash-symbolic");
    m_pic_remove.set_tooltip_text("Remove the picture (Ctrl+Z puts it back)");
    m_pic_remove.add_css_class("flat");
    m_pic_remove.signal_clicked().connect([this] {
        if (m_id.empty()) return;
        model::verbs::set_image(m_journal, m_map, m_id, std::nullopt);
        if (const auto* i = m_map.idea(m_id)) fill_picture(*i);
    });
    prow->append(m_pic);
    prow->append(m_pic_label);
    prow->append(m_pic_choose);
    prow->append(m_pic_view);
    prow->append(m_pic_remove);
    box->append(*prow);

    auto scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
    scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    scroll->set_min_content_height(90);
    scroll->set_max_content_height(220);
    scroll->set_propagate_natural_height(true);
    m_notes.set_name(name + ".notes");
    m_notes.set_wrap_mode(Gtk::WrapMode::WORD_CHAR);
    m_notes.set_left_margin(6);
    m_notes.set_right_margin(6);
    m_notes.set_top_margin(4);
    m_notes.set_bottom_margin(4);
    scroll->set_child(m_notes);
    box->append(*scroll);

    auto tip = Gtk::make_managed<Gtk::Label>("Notes show in the hint card.  Enter or click away to finish.");
    tip->add_css_class("dim-label");
    tip->set_xalign(0);
    tip->set_wrap(true);
    tip->set_max_width_chars(36);
    box->append(*tip);
    set_child(*box);
    signal_closed().connect(sigc::mem_fun(*this, &IdeaEditor::finish));
}

void IdeaEditor::open(const Uuid& id, const Gdk::Rectangle& at) {
    const auto* i = m_map.idea(id);
    if (!i) return;
    if (!m_id.empty() && m_id != id) finish();
    m_id = id;
    m_filling = true;
    m_title.set_text(i->title);
    m_notes.get_buffer()->set_text(i->notes);
    for (std::size_t k = 0; k < model::kAllKinds.size(); ++k)
        if (model::kAllKinds[k] == i->kind) m_kind.set_selected(static_cast<guint>(k));
    fill_picture(*i);
    m_filling = false;
    set_pointing_to(at);
    popup();
    m_title.grab_focus();
    m_title.select_region(0, -1);
}

void IdeaEditor::forget() {
    m_id.clear();
    popdown();
}

void IdeaEditor::finish() {   // the popover closed: what was typed becomes steps
    const Uuid id = m_id;
    m_id.clear();
    if (!id.empty()) {
        if (const auto* i = m_map.idea(id)) {
            const std::string title = m_title.get_text();
            if (title != i->title) model::verbs::set_title(m_journal, m_map, id, title);
        }
        if (const auto* i = m_map.idea(id)) {
            const std::string notes = m_notes.get_buffer()->get_text();
            if (notes != i->notes) model::verbs::set_notes(m_journal, m_map, id, notes);
        }
    }
    m_done.emit();
}

// ── s014: the picture ───────────────────────────────────────────────────────

void IdeaEditor::fill_picture(const model::Idea& i) {
    const bool has = bool(i.image);
    const bool there = has && !images().missing(i);
    if (there) m_pic.set(images().file(i).string());
    else m_pic.clear();
    m_pic.set_visible(there);
    m_pic_label.set_text(!has ? "No picture" : there ? "Picture" : "Picture missing");
    m_pic_label.set_tooltip_text(has ? i.image->path : "");
    m_pic_choose.set_label(has ? "Change\u2026" : "Choose\u2026");
    m_pic_view.set_visible(there);
    m_pic_remove.set_visible(has);
}

void IdeaEditor::choose_picture() {
    const Uuid id = m_id;
    auto* win = dynamic_cast<Gtk::Window*>(get_root());
    if (id.empty() || !win) return;
    popdown();   // the title / notes typed so far become steps first (finish)

    auto dialog = Gtk::FileDialog::create();
    dialog->set_title("Choose a picture");
    dialog->set_modal(true);
    auto filters = Gio::ListStore<Gtk::FileFilter>::create();
    auto pics = Gtk::FileFilter::create();
    pics->set_name("Pictures");
    pics->add_pixbuf_formats();
    for (const char* p : {"*.png", "*.PNG", "*.jpg", "*.JPG", "*.jpeg", "*.JPEG", "*.gif", "*.webp", "*.svg", "*.bmp"})
        pics->add_pattern(p);
    filters->append(pics);
    dialog->set_filters(filters);
    dialog->set_default_filter(pics);
    dialog->open(*win, [this, dialog, id](const Glib::RefPtr<Gio::AsyncResult>& result) {
        try {
            auto file = dialog->open_finish(result);
            if (file && !file->get_path().empty()) picture_chosen(id, file->get_path());
        } catch (const Glib::Error& e) {
            if (auto lg = log::get(log::Area::Io)) lg->info("picture: dismissed ({})", e.what());
        }
    });
}

void IdeaEditor::picture_chosen(const Uuid& id, const std::string& file) {
    auto fail = [this](const std::string& why) {
        if (auto lg = log::get(log::Area::Io)) lg->warn("picture: {}", why);
        auto* win = dynamic_cast<Gtk::Window*>(get_root());
        auto alert = Gtk::AlertDialog::create("Can't use that picture");
        alert->set_detail(why);
        if (win) alert->show(*win);
    };
    if (!m_map.idea(id)) return;   // deleted while the dialog was up
    const auto& root = images().root();
    if (root.empty()) { fail("There is nowhere to keep it (no folder for this map)."); return; }
    const auto ref = model::io::import_image(root, file, id);
    if (!ref) { fail("Couldn't copy " + file + " into the map's images."); return; }
    model::verbs::set_image(m_journal, m_map, id, ref);
    const auto* i = m_map.idea(id);
    if (i && images().missing(*i)) {
        // Copied, but it won't decode: say so, and leave it (Ctrl+Z takes it off).
        fail(std::filesystem::path(file).filename().string() + " isn't a picture Noodle can read.");
    }
    if (auto lg = log::get(log::Area::Io)) lg->info("picture: '{}' -> {}", file, ref->path);
}

}  // namespace noodle
