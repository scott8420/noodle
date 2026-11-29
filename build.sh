#!/usr/bin/env bash
# Noodle build: checks the build dependencies, installs any that are missing
# (dnf on Fedora, apt on Debian / Ubuntu, with sudo -- it asks first), then
# configures and builds with cmake.
#
#   ./build.sh            check deps, install what is missing, build
#   ./build.sh --no-deps  skip the dependency check (just cmake)
#
# Deps (Fedora): gtkmm4.0-devel spdlog-devel libepoxy-devel glm-devel
#                glib2-devel cmake gcc-c++ pkgconf-pkg-config ffmpeg-free
#      (Ubuntu): libgtkmm-4.0-dev libspdlog-dev libepoxy-dev libglm-dev
#                libglib2.0-dev-bin cmake g++ pkg-config ffmpeg
# ffmpeg is not linked: Noodle runs it to encode the Space fly-through video
# (File > Export > Space Fly-through, s013). Any ffmpeg on $PATH will do --
# Fedora's ffmpeg-free or RPM Fusion's ffmpeg; it is checked as a command, so
# an ffmpeg already installed is left alone.
set -e
cd "$(dirname "${BASH_SOURCE[0]}")"

# One row per dependency: how to test for it | Fedora package | Debian package
DEPS=(
    "cmd:cmake|cmake|cmake"
    "cmd:c++|gcc-c++|g++"
    "cmd:pkg-config|pkgconf-pkg-config|pkg-config"
    "cmd:glib-compile-resources|glib2-devel|libglib2.0-dev-bin"
    "pc:gtkmm-4.0|gtkmm4.0-devel|libgtkmm-4.0-dev"
    "pc:epoxy|libepoxy-devel|libepoxy-dev"
    "hdr:spdlog/spdlog.h|spdlog-devel|libspdlog-dev"
    "hdr:glm/glm.hpp|glm-devel|libglm-dev"
    "cmd:ffmpeg|ffmpeg-free|ffmpeg"
)

have() {   # have <kind:name>
    local kind=${1%%:*} name=${1#*:}
    case $kind in
        cmd) command -v "$name" >/dev/null 2>&1 ;;
        pc)  command -v pkg-config >/dev/null 2>&1 && pkg-config --exists "$name" ;;
        hdr) command -v c++ >/dev/null 2>&1 &&
             echo "#include <$name>" | c++ -x c++ -std=c++23 -fsyntax-only - >/dev/null 2>&1 ;;
    esac
}

check_deps() {
    local pm="" col=0
    if command -v dnf >/dev/null 2>&1; then pm=dnf; col=1
    elif command -v apt-get >/dev/null 2>&1; then pm=apt; col=2
    fi
    local missing=() what=()
    for row in "${DEPS[@]}"; do
        IFS='|' read -r test fed deb <<< "$row"
        if ! have "$test"; then
            what+=("${test#*:}")
            if [ $col = 2 ]; then missing+=("$deb"); else missing+=("$fed"); fi
        fi
    done
    [ ${#missing[@]} -eq 0 ] && { echo "Dependencies: all present."; return; }
    echo "Missing: ${what[*]}"
    case $pm in
        dnf) echo "Installing: sudo dnf install ${missing[*]}"
             sudo dnf install -y "${missing[@]}" ;;
        apt) echo "Installing: sudo apt-get install ${missing[*]}"
             sudo apt-get update && sudo apt-get install -y "${missing[@]}" ;;
        *)   echo "No dnf or apt-get here. Install these yourself: ${missing[*]}"; exit 1 ;;
    esac
    # Re-check, so a failed install stops here with a clear message, not in cmake.
    for row in "${DEPS[@]}"; do
        IFS='|' read -r test fed deb <<< "$row"
        have "$test" || { echo "Still missing after install: ${test#*:}"; exit 1; }
    done
}

[ "$1" = "--no-deps" ] || check_deps

if [ ! -f build/CMakeCache.txt ] && command -v ninja >/dev/null; then
    cmake -B build -G Ninja
else
    cmake -B build
fi
cmake --build build -j"$(nproc)"
echo ""
echo "Built: ./build/noodle, ./build/noodle_selftest, ./build/libs/noodlefmt/noodlefmt_test"
