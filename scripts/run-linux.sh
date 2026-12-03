#!/usr/bin/env bash
# Start the native build. Extra arguments go to wiiboot.
# F11 fullscreen. A gamepad acts as the Classic Controller.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
B="$ROOT/upstream/pc-thelaststory/build"
cd "$B/run1"
exec ../recomp-build/wiiboot ../extract --symbols ../recomp/symbols.tsv \
    --nand ../nand --fonts ../fonts --shader-list ../../tools/shaderlist.txt "$@"
