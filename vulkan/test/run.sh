#!/usr/bin/env bash
# The renderer's check without a game: hand-made GX scenes drawn with OpenGL and with Vulkan,
# and what the game would read back compared (the EFB's colour and depth, an EFB copy).
#
#   vulkan/test/run.sh                 # after pandora-tower/build.sh (it uses that wiikit)
#   vulkan/test/run.sh 2               # at twice the Wii's resolution
#   SCENES_SHADER_LIST=pandora-tower/shaderlist.txt vulkan/test/run.sh
#                                      # first, every program a game's list holds, built and drawn
#   WIIKIT_VK_VALIDATE=1 ...           # with Vulkan's validation layer, where installed
#
# No disc and nothing from one: the scenes are made in scenes.cpp. Results in build/scenes/.
set -euo pipefail
FAST="$(cd "$(dirname "$0")/../.." && pwd)"
WIIKIT="${WIIKIT:-$(dirname "$FAST")/pandora-tower/wiikit}"
[ -f "$WIIKIT/runtime/vkgl.cpp" ] || { echo "No wiikit with Vulkan at $WIIKIT: run pandora-tower/build.sh first (or set WIIKIT)."; exit 1; }
. "$FAST/vulkan/fetch.sh"
B="$FAST/build/scenes"
mkdir -p "$B"
cmake -S "$FAST/vulkan/test" -B "$B/build" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DWIIKIT_RUNTIME="$WIIKIT/runtime" \
    -DWIIKIT_GLSLANG="$WIIKIT_GLSLANG" -DWIIKIT_VULKAN_HEADERS="$WIIKIT_VULKAN_HEADERS" > /dev/null
ninja -C "$B/build" scenes
for r in gl vulkan; do
    rm -rf "${B:?}/$r"; mkdir -p "$B/$r"
    (cd "$B/$r" && "$B/build/scenes" "$B/$r" "$r" "${1:-1}" 2> log.txt) || { echo "$r: did not finish, see $B/$r/log.txt"; exit 1; }
    grep -E "^(video|vulkan): " "$B/$r/log.txt" | head -3
done
python3 "$FAST/vulkan/test/compare.py" "$B/gl" "$B/vulkan"
