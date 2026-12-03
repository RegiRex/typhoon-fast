#!/usr/bin/env bash
# Show the settings menu, start the game and record the session, so it can be looked at later.
# MENU=0 skips the menu and plays with the settings of the last time.
# Extra arguments go to wiiboot. F11 fullscreen. A gamepad acts as the Classic Controller.
#
# Each run gets a folder, sessions/<date_time>/ (not in git, never uploaded):
#   game.log       speed once a second, every late frame, every error, with the time of day
#   frames/        a picture of the game's own window (not the desktop) about every 10 s
#   savedata.dat   a copy of the save as it was when the game closed
# RECORD=0 scripts/run-linux.sh plays without recording.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
B="$ROOT/upstream/pc-thelaststory/build"
cd "$B/run1"
IMAGE="$(cat ../extract/image.txt)"
[ -f "$IMAGE" ] || { echo "The disc image is not at $IMAGE any more. Run scripts/build-linux.sh with its new path."; exit 1; }
GAME=(../recomp-build/wiiboot ../extract --image "$IMAGE" --symbols ../recomp/symbols.tsv
      --nand ../nand --fonts ../fonts --shader-list ../../tools/shaderlist.txt)
[ "${MENU:-1}" = 0 ] && GAME+=(--settings) || GAME+=(--menu)
if [ "${RECORD:-1}" = 0 ]; then exec "${GAME[@]}" "$@"; fi

OUT="$ROOT/sessions/$(date +%Y-%m-%d_%H%M%S)"
mkdir -p "$OUT/frames"

# The game writes large PNGs: shrink each to a small JPEG once it is complete.
shrink() {
    command -v magick >/dev/null || return 0
    find "$OUT/frames" -name '*.png' "$@" -print0 | while IFS= read -r -d '' f; do
        nice magick "$f" -resize 960x "${f%.png}.jpg" && rm -f "$f"
    done
}
( while sleep 15; do shrink -mmin +0.1 || true; done ) &
SHRINKER=$!
finish() {
    kill "$SHRINKER" 2>/dev/null || true
    # the menu was closed without playing: nothing to keep
    grep -q 'wiiboot: ' "$OUT/game.log" 2>/dev/null || { rm -f "$OUT/game.log"; rmdir "$OUT/frames" "$OUT"; return; }
    shrink || true
    cp ../nand/title/00010000/534c5345/data/savedata.dat "$OUT/" 2>/dev/null || true
    echo "Session recorded in $OUT"
}
trap finish EXIT

# PERF: the speed line each second. HITCH: frames later than 50 ms and what the game was doing.
WIIKIT_PERF=1 TLS_HITCH=1 "${GAME[@]}" --dump "$OUT/frames" --dump-every 600 "$@" 2>&1 |
    gawk '{ print strftime("%H:%M:%S"), $0; fflush() }' > "$OUT/game.log"
