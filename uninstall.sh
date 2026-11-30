#!/usr/bin/env bash
# uninstall.sh -- remove what install.sh put down, exactly (from its manifest).
#
#   ./uninstall.sh               from ~/.local
#   ./uninstall.sh --system      from /usr/local
#   ./uninstall.sh --prefix DIR  from DIR
#   ./uninstall.sh --purge       also settings, recents and cache
#                                (never your .noodle maps)
set -euo pipefail

APP=noodle
PREFIX="$HOME/.local"
PURGE=0
while [ $# -gt 0 ]; do
    case "$1" in
        --system) PREFIX=/usr/local ;;
        --prefix) PREFIX="${2:?--prefix needs a DIR}"; shift ;;
        --purge)  PURGE=1 ;;
        *) echo "unknown option: $1" >&2; exit 1 ;;
    esac
    shift
done

MANIFEST="$PREFIX/share/$APP/install-manifest.txt"
[ -f "$MANIFEST" ] || { echo "No install manifest at $MANIFEST -- nothing to remove." >&2; exit 1; }
SUDO=""; [ -w "$MANIFEST" ] || SUDO=sudo

real_prefix="$(realpath -m "$PREFIX")"
while IFS= read -r f; do
    [ -n "$f" ] || continue
    case "$(realpath -m "$f")" in
        "$real_prefix"/*) $SUDO rm -f "$f" ;;
        *) echo "skipped (outside prefix): $f" >&2 ;;
    esac
done < "$MANIFEST"
$SUDO rmdir "$PREFIX/share/$APP" 2>/dev/null || true

command -v gtk4-update-icon-cache >/dev/null && $SUDO gtk4-update-icon-cache -qtf "$PREFIX/share/icons/hicolor" || true
command -v update-desktop-database >/dev/null && $SUDO update-desktop-database -q "$PREFIX/share/applications" || true
[ -d "$PREFIX/share/mime" ] && command -v update-mime-database >/dev/null && $SUDO update-mime-database "$PREFIX/share/mime" || true

if [ "$PURGE" = 1 ]; then
    rm -rf "${XDG_CONFIG_HOME:-$HOME/.config}/$APP" \
           "${XDG_DATA_HOME:-$HOME/.local/share}/$APP" \
           "${XDG_CACHE_HOME:-$HOME/.cache}/$APP"
    echo "Purged settings, recents and cache."
fi
echo "Noodle removed from $PREFIX"
