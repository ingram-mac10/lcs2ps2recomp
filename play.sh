#!/bin/sh
# Plays the game: ./play.sh [disc.iso]. Default disc: ../GTA_LCS_USA.iso. Saves go to userdata/ here (LCS_DATA_DIR
# overrides). Runs play/lcs, a copy of the ThinLTO build.
#   ./play.sh --update     copy the newest build there; the one it replaces is kept as play/lcs.previous
#   ./play.sh --install FILE   the same with this build (tools/build.py --install, the launcher)
#   ./play.sh --previous   swap play/lcs and play/lcs.previous
# None does anything while the game is open.
here=$(cd "$(dirname "$0")" && pwd) || exit 1
case "$1" in
--update | --install | --previous)
    for exe in /proc/[0-9]*/exe; do
        case "$(readlink "$exe" 2>/dev/null)" in
        "$here/play/"*)
            echo "The game is open: close it first." >&2
            exit 3
            ;;
        esac
    done
    ;;
esac
if [ "$1" = "--update" ] || [ "$1" = "--install" ]; then
    new="$here/build/lto/third_party/PS2Recomp/ps2xRuntime/lcs"
    [ "$1" = "--install" ] && new="$2"
    if [ ! -f "$new" ]; then
        echo "There is no build to install: $new" >&2
        exit 1
    fi
    mkdir -p "$here/play" || exit 1
    if cmp -s "$new" "$here/play/lcs"; then
        echo "play/lcs is the newest build already."
        exit 0
    fi
    cp -p "$new" "$here/play/lcs.new" || exit 1
    rm -f "$here/play/build_info.json" # what play/lcs was built from: written by tools/build.py --install
    if [ -f "$here/play/lcs" ]; then
        mv "$here/play/lcs" "$here/play/lcs.previous" || exit 1
    fi
    mv "$here/play/lcs.new" "$here/play/lcs"
    exit
fi
if [ "$1" = "--previous" ]; then
    if [ ! -f "$here/play/lcs.previous" ]; then
        echo "There is no previous build." >&2
        exit 1
    fi
    rm -f "$here/play/build_info.json"
    mv "$here/play/lcs" "$here/play/lcs.swap" && mv "$here/play/lcs.previous" "$here/play/lcs" &&
        mv "$here/play/lcs.swap" "$here/play/lcs.previous"
    exit
fi
cd "$here/play" || exit 1
LCS_DATA_DIR="${LCS_DATA_DIR:-$here/userdata}" exec ./lcs "${1:-$here/../GTA_LCS_USA.iso}"
