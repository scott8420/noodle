#include "core/Shortcuts.hpp"

#include <algorithm>
#include <cctype>
#include <map>

namespace noodle::core {

// ─────────────────────────────────────────────────────────────────────────────
// Accel formatting
// ─────────────────────────────────────────────────────────────────────────────
namespace {

std::string lower(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (char c : s) o += char(std::tolower((unsigned char)c));
    return o;
}

// GTK key name -> display glyph. Single alpha keys uppercase; named keys map to a
// glyph where one reads better, otherwise the name is prettified.
std::string map_key(const std::string& key) {
    if (key.empty()) return "";
    static const std::map<std::string, std::string> named = {
        {"comma", ","},     {"period", "."},     {"question", "?"},
        {"slash", "/"},     {"minus", "\u2212"}, {"plus", "+"},
        {"equal", "="},     {"space", "Space"},
        {"Return", "Enter"},{"Escape", "Esc"},
        {"Left", "\u2190"}, {"Right", "\u2192"}, {"Up", "\u2191"}, {"Down", "\u2193"},
        {"Delete", "Del"},  {"BackSpace", "Backspace"},
        {"Page_Up", "Page Up"}, {"Page_Down", "Page Down"},
        {"KP_Add", "Keypad +"}, {"KP_Subtract", "Keypad \u2212"}, {"KP_0", "Keypad 0"},
    };
    auto it = named.find(key);
    if (it != named.end()) return it->second;
    if (key.size() == 1) {
        std::string s = key;
        s[0] = char(std::toupper((unsigned char)s[0]));
        return s;
    }
    std::string s = key;
    for (char& c : s)
        if (c == '_') c = ' ';
    return s;
}

// Split an accel into its modifier flags + bare key name. Shared by
// format_accel and any future consumer so they can't disagree.
struct Parsed { bool ctrl = false, alt = false, shift = false, super = false; std::string key; };

Parsed parse_accel(const std::string& accel) {
    Parsed p;
    std::size_t i = 0;
    while (i < accel.size()) {
        if (accel[i] == '<') {
            std::size_t j = accel.find('>', i);
            if (j == std::string::npos) break;
            const std::string ml = lower(accel.substr(i + 1, j - i - 1));
            if (ml == "ctrl" || ml == "control" || ml == "primary") p.ctrl = true;
            else if (ml == "alt" || ml == "mod1")                   p.alt = true;
            else if (ml == "shift")                                 p.shift = true;
            else if (ml == "super" || ml == "meta" || ml == "mod4") p.super = true;
            i = j + 1;
        } else {
            p.key = accel.substr(i);
            break;
        }
    }
    return p;
}

}  // namespace

std::string format_accel(const std::string& accel) {
    const Parsed p = parse_accel(accel);
    const std::string k = map_key(p.key);
    std::string out;
    auto add = [&](const std::string& s) {
        if (!out.empty()) out += "+";
        out += s;
    };
    if (p.ctrl)  add("Ctrl");
    if (p.alt)   add("Alt");
    if (p.shift) add("Shift");
    if (p.super) add("Super");
    if (!k.empty()) add(k);
    return out;
}

std::string ShortcutSpec::display_keys() const {
    if (!keys.empty()) return keys;
    std::string out;
    for (const auto& a : accels) {
        if (!out.empty()) out += "  /  ";
        out += format_accel(a);
    }
    return out;
}

// ─────────────────────────────────────────────────────────────────────────────
// The registry  (authored section [A-Z] -> row)
// ─────────────────────────────────────────────────────────────────────────────
const std::vector<ShortcutSpec>& shortcut_registry() {
    // Fields: {section, action, accels, keys, description}
    // action non-empty => wired via set_accels_for_action. keys empty => derived.
    // Deliberately small -- a seed proves the SHAPE, not a product's key set. It
    // carries one doc-only row so that half of the paradigm is exercised too.
    static const std::vector<ShortcutSpec> kReg = {
        // ── Canvas (s003) ─────────────────────────────────────────────────────
        // Doc-only: the canvas hears these itself (CanvasView_input.cpp), only
        // while it has the keyboard -- a text box keeps its own Tab and Delete.
        {"Canvas", "", {}, "Double-click", "New idea there (inside a container, if on one); on an idea: edit it"},
        {"Canvas", "", {}, "Tab", "New idea off the selection (kind guessed)"},
        {"Canvas", "", {}, "N", "New free-standing idea"},
        {"Canvas", "", {}, "Enter  /  F2", "Edit the selected idea (title, kind, notes)"},
        {"Canvas", "", {}, "Delete", "Delete the selection (ideas or a thread)"},
        {"Canvas", "", {}, "L", "Thread the two selected ideas"},
        {"Canvas", "", {}, "+  /  -", "Selected thread: heavier / lighter; else zoom"},
        {"Canvas", "", {}, "Arrows  (Shift: further)", "Nudge the selection"},
        {"Canvas", "", {}, "Ctrl+A", "Select every idea"},
        {"Canvas", "", {}, "Home  /  Ctrl+0", "Fit the map  /  zoom 1:1"},
        {"Canvas", "", {}, "Esc", "Cancel a drag, else clear the selection"},

        // ── Diagnostics ───────────────────────────────────────────────────────
        {"Diagnostics", "win.dump-registry", {"<Ctrl>d"}, "",
         "Dump the widget registry to the log"},

        // ── Drawers ───────────────────────────────────────────────────────────
        {"Drawers", "win.toggle-left-drawer",  {"F9"},        "", "Hints drawer (left) -- open / close"},
        {"Drawers", "win.toggle-right-drawer", {"<Shift>F9"}, "", "Report drawer (right) -- open / close"},
        // Doc-only: Esc is heard by the window, and only while a drawer is open.
        {"Drawers", "", {}, "Esc", "Close the open drawer"},

        // ── Edit (s046) ───────────────────────────────────────────────────────
        // Doc-only ON PURPOSE: an accelerator would take Ctrl+Z from every text
        // box. The window hears these instead (Shell_bindings.cpp).
        {"Edit", "", {}, "Ctrl+Z", "Undo -- anywhere but a text box (which keeps its own)"},
        {"Edit", "", {}, "Ctrl+Shift+Z  /  Ctrl+Y", "Redo"},

        // ── File (s003) ───────────────────────────────────────────────────────
        {"File", "win.new",     {"<Ctrl>n"},        "", "New map"},
        {"File", "win.open",    {"<Ctrl>o"},        "", "Open a .noodle map"},
        {"File", "win.save",    {"<Ctrl>s"},        "", "Save"},
        {"File", "win.save-as", {"<Ctrl><Shift>s"}, "", "Save as a new .noodle map"},
        {"File", "win.close-map", {"<Ctrl>w"},      "", "Close the map (s016)"},

        // ── General ───────────────────────────────────────────────────────────
        {"General", "win.shortcuts",     {"<Ctrl>question", "<Ctrl>slash"}, "",
         "Keyboard shortcuts (this window)"},
        {"General", "win.about",         {"F1"}, "", "About Noodle"},
        {"General", "win.quit",          {"<Ctrl>q"}, "", "Quit"},

        // ── Mouse ─────────────────────────────────────────────────────────────
        // Doc-only: a gesture is not a GAction, but the reader still needs it.
        {"Mouse", "", {}, "Drag an idea", "Move it (and the selection); drop on a container to put it inside"},
        {"Mouse", "", {}, "Shift+drag idea to idea", "Draw a thread between them"},
        {"Mouse", "", {}, "Drag on empty", "Select with a rubber band (Shift / Ctrl+click: add)"},
        {"Mouse", "", {}, "Right / middle drag, scroll", "Pan"},
        {"Mouse", "", {}, "Ctrl+scroll, pinch", "Zoom"},
        {"Mouse", "", {}, "Rest on an idea", "Its hint card: notes, threads, container"},

        // ── Outline / Board (s011) ──────────────────────────────────────────
        // Doc-only: the list views hear these themselves (IdeaListView.cpp).
        {"Outline and Board", "", {}, "Click  (Ctrl / Shift: add)", "Select"},
        {"Outline and Board", "", {}, "Double-click  /  F2", "Edit the idea"},
        {"Outline and Board", "", {}, "Enter", "Make it the focus: everything reads out from it"},
        {"Outline and Board", "", {}, "Tab", "A new idea off the selected one"},
        {"Outline and Board", "", {}, "N", "A new idea on its own"},
        {"Outline and Board", "", {}, "Delete", "Delete the selected ideas"},
        {"Outline and Board", "", {}, "Left / Right", "Outline: close / open a row (Left again: to its parent)"},
        {"Outline and Board", "", {}, "The funnel (header)", "Filter: which kinds the shown view shows"},
        // ── Space (s006) ──────────────────────────────────────────────────────
        // Doc-only: the 3D view hears these itself (SpaceView_input.cpp).
        {"Space", "", {}, "Drag", "Orbit the focus"},
        {"Space", "", {}, "Right / middle drag", "Pan"},
        {"Space", "", {}, "Scroll  /  +  /  -", "Closer / farther"},
        {"Space", "", {}, "Click  (Ctrl / Shift: add)", "Select"},
        {"Space", "", {}, "Double-click an idea  /  Enter", "Bring it to the centre: the map re-forms around it"},
        {"Space", "", {}, "Double-click a container", "Fly inside it: its members become the world (s007)"},
        {"Space", "", {}, "Backspace  /  Esc  /  scroll out", "Up a level, out of the container (the breadcrumb jumps)"},
        {"Space", "", {}, "Double-click empty  /  Home", "Fit the map (inside a container: fit it)"},
        {"Space", "", {}, "Arrows", "Hop to the nearest idea that way, and orbit it (s009)"},
        {"Space", "", {}, "Shift+Arrows", "Orbit"},
        {"Space", "", {}, "A", "Anchor on the selected idea: fly to it and orbit it, the map stays put"},
        {"Space", "", {}, "/  or  J", "Jump to an idea by name (as Ctrl+F)"},
        {"Space", "", {}, "F", "Fly: move freely and look round (F or Esc lands)"},
        {"Space", "", {}, "Flying: W A S D  /  Q E", "Forward, left, back, right  /  down, up (Shift: faster)"},
        {"Space", "", {}, "Flying: drag  /  arrows  /  scroll", "Look round where you stand  /  move forward, back"},
        {"Space", "", {}, "Click the axis gizmo (bottom right)", "Look along that axis; again: from the other side"},
        {"Space", "", {}, "S  /  R", "Sphere  /  Rings"},
        {"Space", "", {}, "Delete", "Delete the selection"},
        {"Space", "", {}, "Tab", "New idea off the selection -- it blooms out of it (s008)"},
        {"Space", "", {}, "N", "New idea (inside the container you are in)"},
        {"Space", "", {}, "F2", "Edit the selected idea (title, kind, notes)"},
        {"Space", "", {}, "Tidy (View menu, toolbar)", "Everything settles into orbit"},
        {"Space", "", {}, "Esc", "Clear the selection"},

        // ── Tools (s005) ──────────────────────────────────────────────────────
        // Doc-only: the canvas hears these (CanvasView_input.cpp); the toolbar
        // on the canvas's left edge shows which tool is on.
        {"Tools", "", {}, "V", "Select and move (the usual tool)"},
        {"Tools", "", {}, "B", "Band select: drag a box from anywhere, even over an idea"},
        {"Tools", "", {}, "H", "Pan: the left button moves the camera"},
        {"Tools", "", {}, "T", "Thread: drag from one idea to another (no Shift)"},
        {"Tools", "", {}, "1  /  2  /  3", "Place a core / part / embellishment with the next click"},
        {"Tools", "", {}, "4  /  5", "Place a cloud / container with the next click"},
        {"Tools", "", {}, "Esc", "Back to Select"},

        // ── View (s006) ───────────────────────────────────────────────────────
        {"View", "win.view-canvas", {"<Ctrl>1"}, "", "The canvas (2D)"},
        {"View", "win.view-space",  {"<Ctrl>2"}, "", "Space (3D)"},
        {"View", "win.view-outline", {"<Ctrl>3"}, "", "The outline (s011)"},
        {"View", "win.view-board",  {"<Ctrl>4"}, "", "The board (s011)"},
        {"View", "win.jump",        {"<Ctrl>f"}, "", "Space: jump to an idea by name (into its container) (s009)"},

    };
    return kReg;
}

// ─────────────────────────────────────────────────────────────────────────────
// Collision detection
// ─────────────────────────────────────────────────────────────────────────────
std::vector<std::string> find_accel_collisions() {
    std::map<std::string, std::pair<int, bool>> seen;  // accel -> {count, any_action}
    for (const auto& s : shortcut_registry())
        for (const auto& a : s.accels) {
            auto& e = seen[a];
            e.first += 1;
            if (!s.action.empty()) e.second = true;
        }
    std::vector<std::string> out;
    for (const auto& [accel, e] : seen)
        if (e.first >= 2 && e.second) out.push_back(accel);  // std::map keeps it sorted+unique
    return out;
}

}  // namespace noodle::core
