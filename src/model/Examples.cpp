#include "model/Examples.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

// model::examples -- see the header. The HSV map, idea by idea:
//
//   HSV colour model (core, globe) -- the focus
//     Hue / Saturation / Value  (parts; heaviest thread to Hue, so it is in front)
//       Hue wheel        (container, sphere): six hues at 60 deg steps, each
//                        coloured by its own HSV, a ring of neighbour threads
//                        and three light threads between complements
//       Saturation ramp  (container, box): S 0 / 50 / 100 % at H 210, V 90 %
//       Value ramp       (container, box): V 0 / 50 / 100 % at H 210, S 80 %
//     RGB (part): how HSV is RGB re-arranged -- V = max, S = (max - min) / max
//     embellishments (rect): the ranges, the two degenerate cases (grey has no
//     hue, black has no hue or saturation), HSL, why pickers use HSV;
//     the cylinder / cone picture as a cloud.
//
// Weights say how strongly an idea belongs to another: 3 for the defining
// Hue, 2 for the other two channels and for each channel -> its swatches,
// 1 ordinary, 0.4-0.5 for asides and cross-links.

namespace noodle::model::examples {

Colour hsv(double h, double s, double v) {
    h = std::fmod(h, 360.0);
    if (h < 0) h += 360.0;
    s = std::clamp(s, 0.0, 1.0);
    v = std::clamp(v, 0.0, 1.0);
    const double c = v * s;
    const double hp = h / 60.0;
    const double x = c * (1 - std::fabs(std::fmod(hp, 2.0) - 1));
    double r = 0, g = 0, b = 0;
    switch (static_cast<int>(hp)) {
        case 0:  r = c; g = x; break;
        case 1:  r = x; g = c; break;
        case 2:  g = c; b = x; break;
        case 3:  g = x; b = c; break;
        case 4:  r = x; b = c; break;
        default: r = c; b = x; break;
    }
    const double mm = v - c;
    const auto q = [](double f) { return static_cast<std::uint8_t>(std::lround(std::clamp(f, 0.0, 1.0) * 255.0)); };
    return {q(r + mm), q(g + mm), q(b + mm), 255};
}

namespace {

struct Builder {
    Map& m;
    Uuid idea(const std::string& title, Kind k, std::optional<Shape> shape, std::optional<Colour> col,
              const Uuid& container, const std::string& notes) {
        Idea i;
        i.id = m.ids().next();
        i.kind = k;
        i.kind_auto = false;   // the example's kinds are chosen, not guessed
        i.shape = shape ? fit_shape(k, *shape) : default_shape(k);
        i.title = title;
        i.notes = notes;
        i.colour = col;
        i.container = container;
        i.order = m.next_order();
        m.put(key::idea(i.id), Record{i});
        return i.id;
    }
    void thread(const Uuid& a, const Uuid& b, double w) {
        Thread t;
        t.id = m.ids().next();
        t.a = a;
        t.b = b;
        t.weight = w;
        t.order = m.next_order();
        m.put(key::thread(t.id), Record{t});
    }
};

}  // namespace

void build_hsv(Map& m) {
    Map::Loading load(m);
    m.reset();
    m.ids().seed(0x485356);   // "HSV": same ids every build
    m.put(key::title(), Record{MapTitle{"HSV colour model"}});
    m.meta().created = "2026-11-29T00:00:00Z";
    m.meta().modified = "2026-11-29T00:00:00Z";

    Builder b{m};
    const auto P = Kind::Part, E = Kind::Embellishment, C = Kind::Container;
    const std::optional<Colour> plain;

    const Uuid hsv_core = b.idea("HSV colour model", Kind::Core, Shape::Globe, plain, {},
        "Hue, Saturation, Value: one colour described the way people talk about it -- which "
        "colour, how strong, how bright -- instead of how much red, green and blue light.\n\n"
        "Every swatch in this map is coloured by its own HSV numbers.");

    // ── the three channels ──────────────────────────────────────────────────
    const Uuid hue = b.idea("Hue", P, Shape::Rounded, plain, {},
        "WHICH colour. An angle round the colour wheel: red 0, yellow 60, green 120, cyan 180, "
        "blue 240, magenta 300, and back to red at 360.");
    const Uuid sat = b.idea("Saturation", P, Shape::Rounded, plain, {},
        "HOW STRONG. 0 % is a grey with no colour at all; 100 % is the purest form of the hue.");
    const Uuid val = b.idea("Value", P, Shape::Rounded, plain, {},
        "HOW BRIGHT. 0 % is black whatever the hue and saturation; 100 % is the brightest the "
        "colour can be.");
    b.thread(hsv_core, hue, 3);
    b.thread(hsv_core, sat, 2);
    b.thread(hsv_core, val, 2);

    // ── the hue wheel: six hues, a ring, complements across it ──────────────
    const Uuid wheel = b.idea("Hue wheel", C, Shape::Sphere, plain, {},
        "Six hues 60 degrees apart, each at full saturation and value. Neighbours are threaded "
        "round the ring; the faint threads cross to each hue's complement, 180 degrees away.");
    b.thread(hue, wheel, 2);
    struct H { const char* name; double deg; };
    const H hues[] = {{"Red", 0}, {"Yellow", 60}, {"Green", 120}, {"Cyan", 180}, {"Blue", 240}, {"Magenta", 300}};
    Uuid sw[6];
    for (int k = 0; k < 6; ++k) {
        const int d = static_cast<int>(hues[k].deg);
        sw[k] = b.idea(std::string(hues[k].name) + " · " + std::to_string(d) + "°", P, Shape::Rounded,
                       hsv(hues[k].deg, 1, 1), wheel,
                       "H " + std::to_string(d) + "°, S 100 %, V 100 %.");
    }
    for (int k = 0; k < 6; ++k) b.thread(sw[k], sw[(k + 1) % 6], 1);
    for (int k = 0; k < 3; ++k) b.thread(sw[k], sw[k + 3], 0.4);

    // ── the saturation ramp ─────────────────────────────────────────────────
    const Uuid sramp = b.idea("Saturation ramp", C, Shape::Box, plain, {},
        "One hue (210, a sky blue) at full value, with the saturation turned up from nothing.");
    b.thread(sat, sramp, 2);
    const Uuid s0 = b.idea("S 0 % · grey", P, Shape::Rounded, hsv(210, 0.0, 0.9), sramp, "H 210°, S 0 %, V 90 %.");
    const Uuid s5 = b.idea("S 50 % · muted", P, Shape::Rounded, hsv(210, 0.5, 0.9), sramp, "H 210°, S 50 %, V 90 %.");
    const Uuid s1 = b.idea("S 100 % · vivid", P, Shape::Rounded, hsv(210, 1.0, 0.9), sramp, "H 210°, S 100 %, V 90 %.");
    b.thread(s0, s5, 1);
    b.thread(s5, s1, 1);

    // ── the value ramp ──────────────────────────────────────────────────────
    const Uuid vramp = b.idea("Value ramp", C, Shape::Box, plain, {},
        "The same hue, mostly saturated, with the value turned up from black.");
    b.thread(val, vramp, 2);
    const Uuid v0 = b.idea("V 0 % · black", P, Shape::Rounded, hsv(210, 0.8, 0.0), vramp, "H 210°, S 80 %, V 0 %.");
    const Uuid v5 = b.idea("V 50 % · dim", P, Shape::Rounded, hsv(210, 0.8, 0.5), vramp, "H 210°, S 80 %, V 50 %.");
    const Uuid v1 = b.idea("V 100 % · bright", P, Shape::Rounded, hsv(210, 0.8, 1.0), vramp, "H 210°, S 80 %, V 100 %.");
    b.thread(v0, v5, 1);
    b.thread(v5, v1, 1);

    // ── the ranges ──────────────────────────────────────────────────────────
    b.thread(hue, b.idea("0° to 360°, round", E, Shape::Rect, plain, {},
        "Hue wraps: 359 is next to 0, so 'halfway between red and magenta' is 330, not 150."), 1);
    b.thread(sat, b.idea("0 % = grey, 100 % = pure", E, Shape::Rect, plain, {},
        "Saturation is distance from the grey of the same value."), 1);
    b.thread(val, b.idea("0 % = black, 100 % = brightest", E, Shape::Rect, plain, {},
        "Value is the strongest of the colour's red, green and blue."), 1);

    // ── how the channels relate: the two degenerate cases ───────────────────
    const Uuid no_hue = b.idea("No saturation, no hue", E, Shape::Rect, plain, {},
        "At S = 0 every hue gives the same grey, so the hue is undefined -- a picker keeps the "
        "last one so turning saturation back up returns to it.");
    b.thread(no_hue, sat, 0.5);
    b.thread(no_hue, hue, 0.5);
    b.thread(no_hue, s0, 0.5);
    const Uuid black = b.idea("Black ignores H and S", E, Shape::Rect, plain, {},
        "At V = 0 nothing else matters: every hue at every saturation is black. That pinches the "
        "model to a point at the bottom -- the cone.");
    b.thread(black, val, 0.5);
    b.thread(black, v0, 0.5);

    // ── the shape of the space ──────────────────────────────────────────────
    const Uuid cone = b.idea("A cylinder, or a cone", E, Shape::Cloud, plain, {},
        "Hue is the angle round, saturation the distance out from the axis, value the height. "
        "Drawn honestly the bottom collapses to black: a cone.");
    b.thread(hsv_core, cone, 1);
    b.thread(cone, black, 0.5);

    // ── RGB: where HSV comes from ───────────────────────────────────────────
    const Uuid rgb = b.idea("RGB", P, Shape::Rounded, plain, {},
        "The screen's own model: how much red, green and blue light. HSV is the same cube "
        "stood on its black corner and read in cylindrical terms.");
    b.thread(hsv_core, rgb, 1.5);
    const Uuid vmax = b.idea("V = max(R, G, B)", E, Shape::Rect, plain, {}, "The brightest channel is the value.");
    b.thread(rgb, vmax, 1);
    b.thread(vmax, val, 0.5);
    const Uuid smax = b.idea("S = (max − min) / max", E, Shape::Rect, plain, {},
        "How far apart the strongest and weakest channels are, against the strongest.");
    b.thread(rgb, smax, 1);
    b.thread(smax, sat, 0.5);

    // ── asides ──────────────────────────────────────────────────────────────
    b.thread(hsv_core, b.idea("HSL, a cousin", E, Shape::Rect, plain, {},
        "Hue, Saturation, Lightness: the same hue, but lightness 100 % is always white and the "
        "pure colour sits at 50 %."), 0.5);
    b.thread(hsv_core, b.idea("Why pickers use it", E, Shape::Rect, plain, {},
        "Choose the colour first (hue), then tune it (saturation, value) without the hue "
        "drifting -- which RGB sliders cannot promise."), 0.8);

    m.set_focus(hsv_core);
}

}  // namespace noodle::model::examples
