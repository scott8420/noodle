#!/usr/bin/env bash
# install.sh -- install Noodle.
#
#   ./install.sh                 into ~/.local (no sudo)
#   ./install.sh --release   build an optimised copy in build-release/, install that
#   ./install.sh --system        into /usr/local (sudo)
#   ./install.sh --prefix DIR    into DIR
#   ./install.sh --build         build first (./build.sh)
#
# Installs the binary, the desktop entry, the D-Bus service, the scalable and
# symbolic icons, the map file type (s015: map.noodlemap opens in Noodle), and records every path in share/noodle/install-manifest.txt
# so uninstall.sh removes exactly what was put there. sudo only if the prefix
# isn't writable.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

# --release (see above) may go anywhere on the line: note it, drop it from the
# options the rest of this script reads.
RELEASE=0
BUILD_TREE=build
rel_args=()
for a in "$@"; do
    if [ "$a" = --release ]; then RELEASE=1; BUILD_TREE=build-release; else rel_args+=("$a"); fi
done
set -- ${rel_args[@]+"${rel_args[@]}"}

# A build-release/ made in another folder (the project moved) makes CMake refuse.
# It is only a build folder: start it fresh.
if [ "$RELEASE" = 1 ] && [ -f build-release/CMakeCache.txt ]; then
    was="$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' build-release/CMakeCache.txt)"
    if [ "$(realpath -m "$was")" != "$(realpath .)" ]; then
        echo "build-release/ was made for $was -- starting it fresh"
        rm -rf build-release
    fi
fi

APP=noodle
APP_ID=io.github.scott8420.Noodle
PREFIX="$HOME/.local"
BUILD=0
while [ $# -gt 0 ]; do
    case "$1" in
        --system) PREFIX=/usr/local ;;
        --prefix) PREFIX="${2:?--prefix needs a DIR}"; shift ;;
        --build)  BUILD=1 ;;
        *) echo "unknown option: $1" >&2; exit 1 ;;
    esac
    shift
done

if [ "$RELEASE" = 1 ]; then
    cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
    cmake --build build-release --target noodle -j"$(nproc)"
else
    [ "$BUILD" = 1 ] && ./build.sh
fi
[ -x "$BUILD_TREE/$APP" ] || { echo "No $BUILD_TREE/$APP -- run ./build.sh or pass --build." >&2; exit 1; }

SUDO=""
mkdir -p "$PREFIX" 2>/dev/null || true
[ -w "$PREFIX" ] || SUDO=sudo

BINDIR="$PREFIX/bin"
SHARE="$PREFIX/share"
MANIFEST="$SHARE/$APP/install-manifest.txt"
files=(
    "$BINDIR/$APP"
    "$SHARE/applications/$APP_ID.desktop"
    "$SHARE/dbus-1/services/$APP_ID.service"
    "$SHARE/mime/packages/$APP_ID.xml"
    "$SHARE/icons/hicolor/scalable/apps/$APP_ID.svg"
    "$SHARE/icons/hicolor/symbolic/apps/$APP_ID-symbolic.svg"
    "$MANIFEST"
)

tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
sed "s|@BINDIR@|$BINDIR|g" "data/$APP_ID.desktop.in" > "$tmp/$APP_ID.desktop"
sed "s|@BINDIR@|$BINDIR|g" "data/$APP_ID.service.in" > "$tmp/$APP_ID.service"
printf '%s\n' "${files[@]}" > "$tmp/manifest"

# copy beside, then rename: a running Noodle keeps its old file
$SUDO install -d "$BINDIR" "$SHARE/applications" "$SHARE/dbus-1/services" "$SHARE/mime/packages" \
    "$SHARE/icons/hicolor/scalable/apps" "$SHARE/icons/hicolor/symbolic/apps" "$SHARE/$APP"
$SUDO install -m 755 "$BUILD_TREE/$APP" "$BINDIR/.$APP.new"
$SUDO mv -f "$BINDIR/.$APP.new" "$BINDIR/$APP"
$SUDO install -m 644 "$tmp/$APP_ID.desktop" "$SHARE/applications/$APP_ID.desktop"
$SUDO install -m 644 "$tmp/$APP_ID.service" "$SHARE/dbus-1/services/$APP_ID.service"
$SUDO install -m 644 "data/$APP_ID.svg" "$SHARE/icons/hicolor/scalable/apps/$APP_ID.svg"
$SUDO install -m 644 "data/$APP_ID-symbolic.svg" \
    "$SHARE/icons/hicolor/symbolic/apps/$APP_ID-symbolic.svg"
$SUDO install -m 644 "data/$APP_ID.mime.xml" "$SHARE/mime/packages/$APP_ID.xml"
$SUDO install -m 644 "$tmp/manifest" "$MANIFEST"

command -v gtk4-update-icon-cache >/dev/null && $SUDO gtk4-update-icon-cache -qtf "$SHARE/icons/hicolor" || true
command -v update-desktop-database >/dev/null && $SUDO update-desktop-database -q "$SHARE/applications" || true
command -v update-mime-database >/dev/null && $SUDO update-mime-database "$SHARE/mime" || true

echo "Installed Noodle into $PREFIX"
case ":$PATH:" in *":$BINDIR:"*) ;; *) echo "Note: $BINDIR is not on your PATH." ;; esac
