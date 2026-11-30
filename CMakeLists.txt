cmake_minimum_required(VERSION 3.20)
project(noodle VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTKMM REQUIRED gtkmm-4.0)
find_package(spdlog REQUIRED)
# s006 (M4): the 3D view. libepoxy loads GL (GTK already uses it); glm is the
# maths (header-only). Fedora: libepoxy-devel glm-devel.
# ./build.sh checks for and installs every dependency before it gets here.
pkg_check_modules(EPOXY epoxy)
if(NOT EPOXY_FOUND)
    message(FATAL_ERROR "libepoxy not found. Fedora: sudo dnf install libepoxy-devel   "
                        "Ubuntu: sudo apt install libepoxy-dev   (or run ./build.sh, which installs it)")
endif()
find_path(GLM_INCLUDE_DIR glm/glm.hpp)
if(NOT GLM_INCLUDE_DIR)
    message(FATAL_ERROR "glm not found. Fedora: sudo dnf install glm-devel   "
                        "Ubuntu: sudo apt install libglm-dev   (or run ./build.sh, which installs it)")
endif()

# ── noodle_core -- the GTK-free core (the model side of the one real seam) ──────
# No gtkmm on this library's link line, BY DESIGN: a stray UI include under
# core/ fails to compile, so the seam is enforced by the build graph and the
# core stays headless-testable. (docs/two-layer-seam.md.)
add_library(noodle_core STATIC
    src/core/Recents.cpp
    src/core/Prefs.cpp
    src/core/TextMap.cpp
    # The SHORTCUT-REGISTRY paradigm: one list, two consumers (App wires accels
    # from it, ShortcutsDialog renders from it) so a key and its advertised row
    # can't drift. GTK-free, so it lives in core and the selftest guards it
    # headless -- a pure test proves no two chords collide.
    src/core/Shortcuts.cpp
    # s013 (M9): frames in, a WebM out -- ffmpeg as a child process (POSIX only)
    src/core/Recorder.cpp
    # core/Undo.hpp is the journal (header-only, a template over the app's
    # store). Its own tests use core::Stones, a selftest-only fixture (below).
)
target_include_directories(noodle_core PUBLIC include)
# s013: core::Recorder's writer thread.
find_package(Threads REQUIRED)
target_link_libraries(noodle_core PUBLIC Threads::Threads)
# Vendored nlohmann/json (header-only, MIT), PRIVATE -- an implementation detail
# of the pump, no consumer inherits the include (CANON: surprise-free build).
target_include_directories(noodle_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)

# ── noodlefmt -- M9 (s013): the map format as a library of its own ──────────────
# Folio links it to read a .noodle (R8.1); model/io/Json.cpp is a thin call into
# it, so the schema has ONE implementation. Builds standalone too (its own
# CMakeLists + noodlefmt_test); here it uses Noodle's vendored json.hpp.
add_subdirectory(libs/noodlefmt)

# ── noodle_model -- M1: the map, its verbs, hops, the file pumps ───────────────
# GTK-free like noodle_core (RULES: "model/ is GTK-free and selftested"): no
# gtkmm on the link line, so a UI include under model/ fails to compile.
# docs/model.md is the design; every verb is walked by the selftest gate.
add_library(noodle_model STATIC
    src/model/Map.cpp
    src/model/Hops.cpp
    src/model/Verbs.cpp
    src/model/CanvasGeom.cpp
    # s004 (M3): the layout engine -- a split class (index: include/model/Layout.hpp)
    src/model/Layout.cpp
    src/model/Layout_shells.cpp
    src/model/Layout_tidy.cpp
    src/model/Layout_containers.cpp
    src/model/io/Json.cpp
    src/model/io/Bundle.cpp
    # s005: the maps that ship (the HSV example)
    src/model/Examples.cpp
    # s006 (M4): the Space view's geometry (positions, ribbons, camera, picking)
    src/model/SpaceGeom.cpp
    src/model/SpaceWow.cpp
    src/model/SpaceNav.cpp
    # s011 (M7): the Outline / Board order and the filter presets
    src/model/Outline.cpp
    # s012 (M8): import / export -- the funnel, then one pump per format
    src/model/io/Interchange.cpp
    src/model/io/Csv.cpp
    src/model/io/Opml.cpp
    src/model/io/Markdown.cpp
    # s013 (M9): the fly-through's camera path
    src/model/SpaceTour.cpp
)
target_include_directories(noodle_model PUBLIC include)
target_include_directories(noodle_model PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
target_link_libraries(noodle_model PUBLIC noodlefmt)

# ── Headless selftest -- exercises the core and the model with no display ──────
# core/Stones is the journal's own test fixture (the smallest store that meets
# its contract); it is compiled here only, never into the app.
add_executable(noodle_selftest
    src/selftest.cpp
    src/selftest_model.cpp
    src/selftest_layout.cpp
    src/selftest_example.cpp
    src/selftest_space.cpp
    src/selftest_wow.cpp
    src/selftest_nav.cpp
    src/selftest_outline.cpp
    src/selftest_io.cpp
    src/selftest_folio.cpp
    src/selftest_tour.cpp
    src/selftest_image.cpp
    src/selftest_open.cpp
    src/core/Stones.cpp
)
target_link_libraries(noodle_selftest PRIVATE noodle_core noodle_model)
# s005: the selftest checks the shipped example against the model's build of it.
target_compile_definitions(noodle_selftest PRIVATE NOODLE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

# ── App resources (gresource) -- the RESOURCE-PIPELINE paradigm ────────────────
# glib-compile-resources embeds resources/noodle.gresource.xml into a C source;
# App::on_activate registers it and points the icon theme at the bundle so
# set_icon_name("noodle-logo-symbolic") resolves out of the binary. The generated
# .c compiles as C (project enables C above) so noodle_resources_get_resource()
# has C linkage, matching the extern "C" prototype in App.cpp. Adding an icon:
# drop the .svg in resources/icons/scalable/apps/, list it in the .xml, rebuild.
# (docs/resources-and-dialog-lifetime.md)
find_program(GLIB_COMPILE_RESOURCES glib-compile-resources REQUIRED)
set(NOODLE_GRESOURCE_XML "${CMAKE_CURRENT_SOURCE_DIR}/resources/noodle.gresource.xml")
set(NOODLE_RESOURCES_C   "${CMAKE_CURRENT_BINARY_DIR}/noodle-resources.c")
file(GLOB NOODLE_RESOURCE_FILES
     "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/scalable/apps/*.svg"
     "${CMAKE_CURRENT_SOURCE_DIR}/resources/examples/*/map.json"
     "${CMAKE_CURRENT_SOURCE_DIR}/data/*.svg")
add_custom_command(
    OUTPUT  "${NOODLE_RESOURCES_C}"
    COMMAND "${GLIB_COMPILE_RESOURCES}"
            --target "${NOODLE_RESOURCES_C}"
            --generate-source
            --c-name noodle_resources
            noodle.gresource.xml
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/resources"
    DEPENDS "${NOODLE_GRESOURCE_XML}" ${NOODLE_RESOURCE_FILES}
    COMMENT "Compiling gresource bundle (noodle-resources.c)"
    VERBATIM)

# ── noodle -- the GTK app ───────────────────────────────────────────────────────
# The Shell is a SPLIT CLASS across TUs by category (see the index in
# include/Shell.hpp); all parts compile into the one noodle::Shell.
add_executable(noodle
    ${NOODLE_RESOURCES_C}
    src/main.cpp
    src/App.cpp
    # Follows the desktop's light/dark preference (GTK4 will not do it for us
    # and we do not link libadwaita). Needs no new dependency: the D-Bus and
    # GSettings calls are GIO, which gtkmm-4.0 already brings in.
    src/Appearance.cpp
    src/Shell.cpp
    src/Shell_zones.cpp
    src/Shell_bindings.cpp
    src/Shell_handlers.cpp
    src/Shell_helpers.cpp
    # s003 (M2): the canvas -- a split class like Shell (index: include/CanvasView.hpp)
    src/CanvasView.cpp
    src/CanvasView_draw.cpp
    src/CanvasView_input.cpp
    src/CanvasView_export.cpp
    # s005: the vertical tool strip on the canvas
    src/CanvasToolbar.cpp
    src/IdeaEditor.cpp
    # s006: how a block looks, shared by the canvas and the space's billboards
    src/BlockPaint.cpp
    src/ImageStore.cpp
    # s006 (M4): the 3D view -- a split class (index: include/SpaceView.hpp)
    src/SpaceView.cpp
    src/SpaceView_render.cpp
    src/SpaceView_input.cpp
    src/SpaceView_camera.cpp
    src/SpaceView_text.cpp
    # s013 (M9): the fly-through (frames -> ffmpeg) and its progress window
    src/SpaceView_record.cpp
    src/RecordDialog.cpp
    src/SpaceToolbar.cpp
    src/SpaceCrumbs.cpp
    src/SpaceNav.cpp
    src/SpaceJump.cpp
    # s011 (M7): the Outline and Board views (a shared base) and the filter popover
    src/IdeaListView.cpp
    src/OutlineView.cpp
    src/BoardView.cpp
    src/WelcomePage.cpp
    src/FilterButton.cpp
    src/AboutWindow.cpp
    src/ShortcutsDialog.cpp
    src/Registry.cpp
    src/Log.cpp
)
target_include_directories(noodle PRIVATE include ${GTKMM_INCLUDE_DIRS} ${EPOXY_INCLUDE_DIRS} ${GLM_INCLUDE_DIR})
target_link_libraries(noodle     PRIVATE ${GTKMM_LIBRARIES} ${EPOXY_LIBRARIES} noodle_core noodle_model spdlog::spdlog)
target_link_directories(noodle   PRIVATE ${GTKMM_LIBRARY_DIRS} ${EPOXY_LIBRARY_DIRS})
target_compile_options(noodle    PRIVATE ${GTKMM_CFLAGS_OTHER} ${EPOXY_CFLAGS_OTHER})
