# Sourced by the build scripts: what the Vulkan renderer (vkgl.cpp) is built with, fetched once
# into typhoon-fast/.cache/ as source (about 20 MB, no git history, no test files):
#   glslang         GLSL to SPIR-V as the game runs (BSD-3-Clause and others: its LICENSE.txt)
#   Vulkan-Headers  Vulkan's C headers (Apache-2.0 / MIT)
#   libadrenotools  Android only: loads a Vulkan driver other than the phone's own, such as Mesa's
#                   Turnip, for this app alone and without root (BSD-2-Clause; about 1 MB)
# Sets WIIKIT_GLSLANG, WIIKIT_VULKAN_HEADERS and WIIKIT_ADRENOTOOLS.
_fast="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
_c="$_fast/.cache"
_glslang=15.1.0
_headers=v1.3.275
mkdir -p "$_c"
WIIKIT_GLSLANG="$_c/glslang-$_glslang"
WIIKIT_VULKAN_HEADERS="$_c/Vulkan-Headers-${_headers#v}/include"
_fetch() {                                       # repository, tag, folder; only what is kept
    local tmp="$_c/.fetch-$$"
    rm -rf "$tmp"
    git -c advice.detachedHead=false clone -q --depth 1 -b "$2" "https://github.com/KhronosGroup/$1.git" "$tmp"
    rm -rf "$tmp/.git" "$tmp/Test" "$tmp/gtests" "$tmp/kokoro" "$tmp/ndk_test"
    [ "$1" != Vulkan-Headers ] || find "$tmp" -mindepth 1 -maxdepth 1 ! -name include ! -name 'LICENSE*' -exec rm -rf {} +
    rm -rf "$3"
    mv "$tmp" "$3"
}
if [ ! -f "$WIIKIT_GLSLANG/CMakeLists.txt" ]; then
    echo "Fetching glslang $_glslang (once)"
    _fetch glslang "$_glslang" "$WIIKIT_GLSLANG"
fi
if [ ! -f "$WIIKIT_VULKAN_HEADERS/vulkan/vulkan.h" ]; then
    echo "Fetching Vulkan's headers $_headers (once)"
    _fetch Vulkan-Headers "$_headers" "$(dirname "$WIIKIT_VULKAN_HEADERS")"
fi
_adrenotools=8fae8ce254dfc1344527e05301e43f37dea2df80
WIIKIT_ADRENOTOOLS="$_c/libadrenotools-${_adrenotools:0:7}"
if [ ! -f "$WIIKIT_ADRENOTOOLS/CMakeLists.txt" ]; then
    echo "Fetching libadrenotools ${_adrenotools:0:7} (once)"
    _tmp="$_c/.fetch-$$"
    rm -rf "$_tmp"
    git init -q "$_tmp"
    git -C "$_tmp" fetch -q --depth 1 https://github.com/bylaws/libadrenotools.git "$_adrenotools"
    git -C "$_tmp" -c advice.detachedHead=false checkout -q FETCH_HEAD
    git -C "$_tmp" submodule -q update --init --depth 1
    find "$_tmp" -name .git -prune -exec rm -rf {} +
    rm -rf "$WIIKIT_ADRENOTOOLS"
    mv "$_tmp" "$WIIKIT_ADRENOTOOLS"
fi
unset -f _fetch
unset _fast _c _glslang _headers _adrenotools _tmp
