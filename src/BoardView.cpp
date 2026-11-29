#include "BoardView.hpp"
#include "BlockPaint.hpp"

#include <gtkmm/drawingarea.h>
#include <gtkmm/label.h>
#include <gtkmm/listitem.h>
#include <gtkmm/overlay.h>
#include <gtkmm/picture.h>

#include <algorithm>

// BoardView.cpp -- see the header. One card widget per visible cell,
// recycled by the factory; bind() points it at an idea.

namespace noodle {

using model::Uuid;

namespace {

inline constexpr int kThumbW = 168, kThumbH = 112;

class BoardCard : public Gtk::Box {
public:
    BoardCard(const model::Map& m, const std::function<std::filesystem::path()>& bundle)
        : Gtk::Box(Gtk::Orientation::VERTICAL, 6), m_map(m), m_bundle(bundle) {
        set_name("board.card");
        add_css_class("board-card");
        m_face.set_content_width(kThumbW);
        m_face.set_content_height(kThumbH);
        m_face.set_draw_func(sigc::mem_fun(*this, &BoardCard::draw_face));
        m_picture.set_size_request(kThumbW, kThumbH);
        m_picture.set_can_shrink(true);
#if GTK_CHECK_VERSION(4, 8, 0)
        m_picture.set_content_fit(Gtk::ContentFit::COVER);
#endif
        m_picture.add_css_class("board-thumb");
        m_caption.add_css_class("osd");
        m_caption.add_css_class("board-caption");
        m_caption.set_valign(Gtk::Align::END);
        m_caption.set_halign(Gtk::Align::FILL);
        m_caption.set_ellipsize(Pango::EllipsizeMode::END);
        m_thumb.set_child(m_face);
        m_thumb.add_overlay(m_picture);
        m_thumb.add_overlay(m_caption);
        m_thumb.set_size_request(kThumbW, kThumbH);
        m_meta.add_css_class("dim-label");
        m_meta.add_css_class("caption");
        m_meta.set_ellipsize(Pango::EllipsizeMode::END);
        m_meta.set_max_width_chars(24);
        append(m_thumb);
        append(m_meta);
    }

    void fill(const model::outline::Tree& t) {
        const auto* i = m_map.idea(id);
        if (!i) return;
        m_reached = t.reached.contains(id) ? t.reached.at(id) : true;
        // The idea's image, if it has one and the file is there.
        bool pic = false;
        if (i->image && m_bundle) {
            const auto dir = m_bundle();
            const auto f = dir / i->image->path;
            std::error_code ec;
            if (!dir.empty() && std::filesystem::is_regular_file(f, ec)) {
                m_picture.set_filename(f.string());
                pic = true;
            }
        }
        if (!pic) m_picture.set_paintable({});
        m_picture.set_visible(pic);
        m_caption.set_visible(pic);
        m_caption.set_text(i->title.empty() ? "Untitled" : i->title);
        std::string meta(model::kind_name(i->kind));
        if (const auto* c = m_map.idea(i->container)) meta += " · in " + (c->title.empty() ? std::string("Untitled") : c->title);
        if (i->kind == model::Kind::Container) meta += " · " + std::to_string(m_map.members(id).size()) + " inside";
        const auto n = m_map.threads_of(id).size();
        if (n) meta += " · " + std::to_string(n) + (n == 1 ? " thread" : " threads");
        m_meta.set_text(meta);
        std::string tip = i->title.empty() ? "Untitled" : i->title;
        if (!i->notes.empty()) tip += "\n\n" + i->notes;
        if (id == t.focus) tip += "\n\n(the focus)";
        set_tooltip_text(tip);
        set_opacity(m_reached ? 1.0 : 0.6);
        m_face.queue_draw();
    }

    Uuid id;

private:
    void draw_face(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) {
        const auto* i = m_map.idea(id);
        // The canvas's own ground, so a block looks as it does there.
        paint::rounded(cr, {0, 0, double(w), double(h)}, 10);
        paint::set(cr, paint::kBg);
        cr->fill();
        if (!i) return;
        auto lay = m_face.create_pango_layout(i->title.empty() ? "Untitled" : i->title);
        paint::style_title(lay, *i);
        auto sz = paint::block_size(lay, i->shape);
        // Fit the block in the thumb (scale down only).
        const double s = std::min({1.0, (w - 16.0) / sz.w, (h - 16.0) / sz.h});
        cr->save();
        cr->translate(w / 2.0, h / 2.0);
        cr->scale(s, s);
        paint::BlockLook look;
        look.line = 1.0 / std::max(s, 0.3);
        paint::block(cr, *i, {-sz.w / 2, -sz.h / 2, sz.w, sz.h}, lay, look);
        cr->restore();
    }

    const model::Map& m_map;
    const std::function<std::filesystem::path()>& m_bundle;
    Gtk::Overlay      m_thumb;
    Gtk::DrawingArea  m_face;
    Gtk::Picture      m_picture;
    Gtk::Label        m_caption, m_meta;
    bool              m_reached = true;
};

}  // namespace

BoardView::BoardView(model::Map& map, model::MapJournal& journal)
    : IdeaListView(map, journal, "board", model::views::kBoard),
      m_store(Gio::ListStore<IdeaItem>::create()),
      m_factory(Gtk::SignalListItemFactory::create()),
      m_grid("board.grid") {
    m_factory->signal_setup().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        li->set_child(*Gtk::make_managed<BoardCard>(m_map, m_bundle));
    });
    m_factory->signal_bind().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        auto* c = dynamic_cast<BoardCard*>(li->get_child());
        auto item = std::dynamic_pointer_cast<IdeaItem>(li->get_item());
        if (!c || !item) return;
        c->id = item->id();
        c->fill(m_tree);
        m_rows[c->id] = c;
    });
    m_factory->signal_unbind().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        if (auto* c = dynamic_cast<BoardCard*>(li->get_child()))
            if (auto it = m_rows.find(c->id); it != m_rows.end() && it->second == c) m_rows.erase(it);
    });
    auto sel = Gtk::MultiSelection::create(m_store);
    m_grid.set_model(sel);
    m_grid.set_factory(m_factory);
    m_grid.set_max_columns(12);
    m_grid.set_min_columns(1);
    m_grid.set_enable_rubberband(true);
    m_grid.add_css_class("board-grid");
    m_grid.signal_activate().connect([this](guint pos) { activate_pos(pos); });
    set_list(m_grid, sel);
}

void BoardView::rebuild_model() {
    std::vector<Glib::RefPtr<IdeaItem>> items;
    for (const Uuid& id : m_tree.order()) items.push_back(IdeaItem::create(id));
    m_store->splice(0, m_store->get_n_items(), items);
}

Uuid BoardView::id_at(guint pos) const {
    auto item = m_store->get_item(pos);
    return item ? item->id() : Uuid{};
}

void BoardView::scroll_to_pos(guint pos) {
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_grid_view_scroll_to(m_grid.gobj(), pos, GTK_LIST_SCROLL_FOCUS, nullptr);
#else
    (void)pos;
#endif
}

}  // namespace noodle
