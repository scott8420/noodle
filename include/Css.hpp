#pragma once

namespace noodle {

// The app stylesheet, installed once in App::on_activate (after the light/dark
// choice, so `currentColor` and `.background` below already mean the right thing).
//
// The drawer tabs are invisible-until-hover ENTIRELY IN CSS: opacity 0 with a
// :hover override and a transition. The widget is always present and always
// clickable; CSS only fades it in. Toggling opacity / visibility from C++ on
// motion was tried in Folio and abandoned -- this is the reliable idiom.
//
// No colour literals and no named theme colours (@window_bg_color is not
// defined by every GTK theme -- in the sandbox it silently dropped the rule and
// the panel went transparent). The panel takes the theme's own `.background`
// class (added in C++), and everything else is `currentColor` at an alpha, so
// the drawers follow the desktop's light/dark preference with the window.
inline const char* NOODLE_CSS = R"CSS(
    /* The pull tabs: always present, quiet until hovered. */
    .drawer-tab, .drawer-tab-right {
        background-image: none;
        background-color: alpha(currentColor, 0.10);
        font-size: 16px;
        border: 1px solid alpha(currentColor, 0.20);
        min-width: 22px;
        min-height: 160px;
        padding: 0;
        box-shadow: none;
        opacity: 0;
        transition: opacity 160ms ease;
    }
    .drawer-tab       { border-left: none;  border-radius: 0 10px 10px 0; }
    .drawer-tab-right { border-right: none; border-radius: 10px 0 0 10px; }
    .drawer-tab:hover, .drawer-tab-right:hover {
        background-color: alpha(currentColor, 0.20);
        opacity: 1;
    }

    /* The panel the revealer slides in. Opaque via the theme's .background
       class (C++ adds it); here only the edge and the shadow on the open side. */
    .drawer-panel { padding: 12px; }
    .drawer-panel.left  { border-right: 1px solid alpha(currentColor, 0.15);
                          box-shadow: 2px 0 10px alpha(black, 0.25); }
    .drawer-panel.right { border-left: 1px solid alpha(currentColor, 0.15);
                          box-shadow: -2px 0 10px alpha(black, 0.25); }

    /* s005: the canvas toolbar -- a floating OSD card of flat icon buttons. */
    .canvas-toolbar { padding: 6px; border-radius: 12px; }
    .canvas-toolbar button { min-width: 34px; min-height: 34px; padding: 0; }

    /* s007: the Space view's breadcrumb -- a small OSD card, top centre. */
    .space-crumbs { padding: 3px 4px; border-radius: 10px; }
    .space-crumbs button { min-height: 28px; padding: 0 8px; }

    /* s011 (M7): the Outline / Board. The filter button glows while on; the
       bar names what the shown list hides. currentColor only (see above). */
    .filter-on { background-color: alpha(currentColor, 0.16); border-radius: 6px; }
    .filter-bar { padding: 6px 12px; background-color: alpha(currentColor, 0.07);
                  border-bottom: 1px solid alpha(currentColor, 0.12); }
    .idea-list listview row { padding: 3px 8px; }
    .board-grid { padding: 12px; }
    .board-grid child { padding: 8px; border-radius: 12px; }
    .board-card { padding: 2px; }
    .board-thumb { border-radius: 10px; }
    .board-caption { padding: 2px 8px; border-radius: 0 0 10px 10px; font-weight: bold; }

    /* Transparent click-away catcher; shown only while a drawer is open. */
    .drawer-scrim { background-color: transparent; }
)CSS";

}  // namespace noodle
