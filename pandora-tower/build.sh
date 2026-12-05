#!/usr/bin/env bash
# Build Pandora's Tower (North American disc, SX3EXJ) as a native Linux program.
#
#   pandora-tower/build.sh "/path/to/Pandora's Tower.wbfs"    # first time
#   pandora-tower/build.sh                                    # later: rebuild only
#
# Run typhoon-fast/scripts/build-linux.sh once before: this uses its Python, its Dolphin
# data and its copy of wiikit. Everything made from the disc goes to $WORK
# (by default pandora-tower/ next to typhoon-fast/).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
# As typhoon-fast/pandora-tower/ it works in the folder next to the repo; as pandora-tower/kit/, in the one above.
[ -d "$HERE/../scripts" ] && DEF="$HERE/../../pandora-tower" || DEF="$HERE/.."
WORK="$(realpath -m "${WORK:-$DEF}")"
FAST="${FAST:-$(dirname "$WORK")/typhoon-fast}"
export PATH="$FAST/.venv/bin:$PATH" PYTHONDONTWRITEBYTECODE=1
WIIKIT_REV=a60fb59
mkdir -p "$WORK/build"/{fonts,nand,run1}; cd "$WORK"
if [ ! -d wiikit ]; then
    git clone -q --no-hardlinks "$FAST/upstream/pc-thelaststory/wiikit" wiikit
    git -C wiikit checkout -q "$WIIKIT_REV"
    # the shared patch as it was when this one was made on top of it
    git -C "$FAST" show 9a2f8d1d:patches/wiikit-android-and-image.patch | git -C wiikit apply
    git -C wiikit apply "$HERE/wiikit-pandora.patch"
fi
# The Android changes The Last Story's runtime has had since (OpenGL ES speed, sound buffer, face buttons);
# nothing changes on Linux. Also applied to a copy of wiikit made before this patch existed.
# the Vulkan patch sits on top of the Android one, so once it is in, the Android one is too
git -C wiikit apply --reverse --check "$HERE/wiikit-pandora-vulkan.patch" 2>/dev/null ||
git -C wiikit apply --reverse --check "$HERE/wiikit-pandora-android.patch" 2>/dev/null ||
    git -C wiikit apply "$HERE/wiikit-pandora-android.patch"
# Vulkan (the default; OpenGL stays a setting): the renderer's hooks, and the layer every game shares
git -C wiikit apply --reverse --check "$HERE/wiikit-pandora-vulkan.patch" 2>/dev/null ||
    git -C wiikit apply "$HERE/wiikit-pandora-vulkan.patch"
ln -sfn "$FAST"/menu/menu.{cpp,h} wiikit/runtime/      # the settings menu every game shares
ln -sfn "$FAST"/vulkan/vkgl.cpp wiikit/runtime/         # Vulkan under the renderer
. "$FAST/vulkan/fetch.sh"
cp -n "$FAST"/.cache/dolphin-data/GC/* build/fonts/ || true
[ $# -lt 1 ] || python "$FAST/tools/prepare_disc.py" "$1" build/extract
echo "bdbd1e9153220a3a0b092f8319127f59093d3c16  build/extract/sys/main.dol" | sha1sum -c --quiet ||
    { echo "Not the North American version these names were made for."; exit 1; }
python -m wiikit.recomp build/extract/sys/main.dol --out build/recomp --symbols "$HERE/names.tsv" --hooks "$HERE/hooks.txt"
cmake -S build/recomp -B build/recomp-build -G Ninja -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS_RELEASE="-O2 -march=native -ffp-contract=off" -DWIIKIT_EXTRA="$HERE/pandora.cmake" \
    -DWIIKIT_GLSLANG="$WIIKIT_GLSLANG" -DWIIKIT_VULKAN_HEADERS="$WIIKIT_VULKAN_HEADERS"
ninja -C build/recomp-build
echo "Run: $HERE/run.sh"
