#!/usr/bin/env bash
# Play Pandora's Tower. Saves are in $WORK/build/nand. F11 fullscreen.
# A gamepad acts as the Classic Controller; keys are in $WORK/build/keys.txt.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
# As typhoon-fast/pandora-tower/ it works in the folder next to the repo; as pandora-tower/kit/, in the one above.
[ -d "$HERE/../scripts" ] && DEF="$HERE/../../pandora-tower" || DEF="$HERE/.."
WORK="$(realpath -m "${WORK:-$DEF}")"
cd "$WORK/build/run1"
# Opens the settings menu first; MENU=0 plays with the settings of the last time.
# Options given here win over the menu's. The last run's speed and late frames are in $WORK/build/last-run.log.
[ "${MENU:-1}" = 0 ] && ASK=--settings || ASK=--menu
export __GL_THREADED_OPTIMIZATIONS="${__GL_THREADED_OPTIMIZATIONS:-0}"   # as this game was tuned
WIIKIT_PERF=1 exec ../recomp-build/wiiboot ../extract --image "$(cat ../extract/image.txt)" \
    --symbols ../recomp/symbols.tsv --nand ../nand --fonts ../fonts "$ASK" --shader-list "$HERE/shaderlist.txt" "$@" > ../last-run.log 2>&1
