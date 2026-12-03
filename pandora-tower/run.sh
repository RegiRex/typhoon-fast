#!/usr/bin/env bash
# Play Pandora's Tower. Saves are in $WORK/build/nand. F11 fullscreen.
# A gamepad acts as the Classic Controller; keys are in $WORK/build/keys.txt.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
# As typhoon-fast/pandora-tower/ it works in the folder next to the repo; as pandora-tower/kit/, in the one above.
[ -d "$HERE/../scripts" ] && DEF="$HERE/../../pandora-tower" || DEF="$HERE/.."
WORK="$(realpath -m "${WORK:-$DEF}")"
cd "$WORK/build/run1"
exec ../recomp-build/wiiboot ../extract --image "$(cat ../extract/image.txt)" \
    --symbols ../recomp/symbols.tsv --nand ../nand --fonts ../fonts "$@"
