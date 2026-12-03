#!/usr/bin/env bash
# Play Pandora's Tower. Saves are in $WORK/build/nand. F11 fullscreen.
# A gamepad acts as the Classic Controller; keys are in $WORK/build/keys.txt.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
# As typhoon-fast/pandora-tower/ it works in the folder next to the repo; as pandora-tower/kit/, in the one above.
[ -d "$HERE/../scripts" ] && DEF="$HERE/../../pandora-tower" || DEF="$HERE/.."
WORK="$(realpath -m "${WORK:-$DEF}")"
cd "$WORK/build/run1"
# The NVIDIA chip if there is one (GPU=builtin for the other). The last run's
# speed and late frames are in $WORK/build/last-run.log.
NV=/usr/share/glvnd/egl_vendor.d/10_nvidia.json
if [ "${GPU:-nvidia}" = nvidia ] && [ -e "$NV" ] && [ -e /dev/nvidia0 ]; then
    export __NV_PRIME_RENDER_OFFLOAD=1 __GLX_VENDOR_LIBRARY_NAME=nvidia __EGL_VENDOR_LIBRARY_FILENAMES="$NV"
fi
WIIKIT_PERF=1 exec ../recomp-build/wiiboot ../extract --image "$(cat ../extract/image.txt)" \
    --symbols ../recomp/symbols.tsv --nand ../nand --fonts ../fonts --shader-list "$HERE/shaderlist.txt" "$@" > ../last-run.log 2>&1
