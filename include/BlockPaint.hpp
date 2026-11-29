#pragma once
// paint -- how an idea LOOKS, shared by the two views that draw one (s006).
//
// The Canvas paints blocks straight onto its Cairo context; the Space view
// paints the same block into an image and uploads it as a billboard texture.
// Both call these, so a kind's colour, a shape's outline and a title's font
// are one fact, not two copies that drift (CANON: one source).
//
// GTK side (Cairo + Pango), not model/: it measures text.
#include "model/CanvasGeom.hpp"
#include "model/Map.hpp"
#include "model/Types.hpp"

#include <cairomm/context.h>
#include <pangomm/layout.h>

namespace noodle::paint {

struct Rgb { double r, g, b; };

inline constexpr Rgb kBg     {0.075, 0.082, 0.102};
inline constexpr Rgb kText   {0.94, 0.94, 0.95};
inline constexpr Rgb kAccent {0.42, 0.68, 1.00};

inline constexpr int kWrap = 168;   // px: a block's text column

Rgb kind_colour(const model::Idea& i);             // its own colour, else its kind's
Rgb mix(Rgb a, Rgb b, double t);
void set(const Cairo::RefPtr<Cairo::Context>& cr, Rgb c, double a = 1);
const char* font_for(model::Kind k);

void rounded(const Cairo::RefPtr<Cairo::Context>& cr, const model::canvas::Rect& b, double r);
void cloud(const Cairo::RefPtr<Cairo::Context>& cr, const model::canvas::Rect& b);
void shape_path(const Cairo::RefPtr<Cairo::Context>& cr, model::Shape s, const model::canvas::Rect& b);

// Dress a layout made from the idea's title (the widget makes it, so it has
// the widget's Pango context): font by kind, a centred column kWrap wide, at
// most four lines.
void style_title(const Glib::RefPtr<Pango::Layout>& lay, const model::Idea& i);
// The block a styled title needs, by shape (px).
model::canvas::Size block_size(const Glib::RefPtr<Pango::Layout>& lay, model::Shape shape);

struct BlockLook {
    bool   selected = false;
    bool   hovered  = false;
    bool   dimmed   = false;   // something else is selected
    double line     = 1.0;     // outline width multiplier (the canvas: 1 / sqrt(zoom))
};
// The block: shape filled by kind (a globe lit from the top left), outline,
// the title centred. `b` is the block's box in the context's units.
void block(const Cairo::RefPtr<Cairo::Context>& cr, const model::Idea& i, const model::canvas::Rect& b,
           const Glib::RefPtr<Pango::Layout>& title, const BlockLook& look);

// s008 -- the hint card (R1.5), shared by the Canvas (painted in place) and
// the Space view (painted into a texture and drawn on top of the scene).
//   hint_markup  what it says: the title, kind (guessed?), container or how
//                many inside, the notes, the threads, a nudge to edit
//   style_hint   dress a layout for it: 240 px column, at most 14 lines
//   hint_card    the shadow, the card edged in the kind's colour, the text;
//                `card` is the card's box (kHintPad around the text)
inline constexpr double kHintPad = 12;
Glib::ustring hint_markup(const model::Map& m, const model::Idea& i, const char* edit_hint);
void style_hint(const Glib::RefPtr<Pango::Layout>& lay);
void hint_card(const Cairo::RefPtr<Cairo::Context>& cr, const model::canvas::Rect& card, const model::Idea& i,
               const Glib::RefPtr<Pango::Layout>& lay);

}  // namespace noodle::paint
