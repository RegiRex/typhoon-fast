#!/usr/bin/env bash
# Build The Last Story as a native Linux program from your own disc image.
#
#   scripts/build-linux.sh "/path/to/Last Story.wbfs"    # first time: everything
#   scripts/build-linux.sh                                # later: recompile + rebuild only
#
# Needs (Arch): python, cmake, clang, sdl3, pkgconf, a GPU with OpenGL 4.5.
# Everything made from the disc goes into upstream/pc-thelaststory/build/,
# which git ignores. Nothing from the disc is ever committed.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PORT="$ROOT/upstream/pc-thelaststory"
BUILD="$PORT/build"
VENV="$ROOT/.venv"
DOLPHIN="$ROOT/.cache/dolphin-data"
# Pinned so the downloaded files never change under us.
DOLPHIN_REV="44f6a703cbf2c49cbb31264126afc28a0debd827"

# The port, pinned by commit. Not a git submodule: this repo uses SHA-256
# object names and the port's uses SHA-1, and git cannot mix the two.
PORT_REPO="https://github.com/vs-sr-dev/pc-thelaststory.git"
PORT_REV="25d7c7d88b97158744d86f3264ebf871b2bd7032"   # session 3; brings wiikit a60fb59 as its own submodule
if [ ! -d "$PORT/.git" ]; then
    git clone -q "$PORT_REPO" "$PORT"
fi
git -C "$PORT" fetch -q origin
git -C "$PORT" checkout -q "$PORT_REV"
git -C "$PORT" submodule update -q --init --recursive

# Our changes: to the runtime (OpenGL ES, reading the disc image directly, the settings menu),
# and to the port (the game's blur effects as settings).
apply() {   # apply DIR PATCH
    git -C "$1" apply --reverse --check "$2" 2>/dev/null || git -C "$1" apply "$2"
}
apply "$PORT/wiikit" "$ROOT/patches/wiikit-android-and-image.patch"
apply "$PORT" "$ROOT/patches/port-effects.patch"
ln -sfn "$ROOT"/menu/menu.{cpp,h} "$PORT/wiikit/runtime/"      # the settings menu every game shares

# A private Python with the two helpers the tools want: pycryptodome makes
# disc decryption fast (pure Python is ~0.5 MB/s), ninja runs the C++ build.
if [ ! -x "$VENV/bin/python" ]; then
    python3 -m venv "$VENV"
    "$VENV/bin/pip" install -q pycryptodome ninja
fi
PY="$VENV/bin/python"
export PATH="$VENV/bin:$PATH"

# Dolphin's function-signature database (names the Nintendo SDK functions in
# the stripped executable) and its free replacement system fonts and DSP table.
mkdir -p "$DOLPHIN/GC"
for f in totaldb.dsy GC/font_western.bin GC/font_japanese.bin GC/dsp_coef.bin; do
    [ -s "$DOLPHIN/$f" ] || curl -sfL -o "$DOLPHIN/$f" \
        "https://raw.githubusercontent.com/dolphin-emu/dolphin/$DOLPHIN_REV/Data/Sys/$f"
done

cd "$PORT"
mkdir -p build/fonts build/nand build/run1
cp -n "$DOLPHIN"/GC/* build/fonts/

if [ $# -ge 1 ]; then
    "$PY" -m wiikit.disc "$1" --info
    "$PY" "$ROOT/tools/prepare_disc.py" "$1" build/extract   # 9 MB; the rest is read from the image while playing
fi
[ -f build/extract/sys/main.dol ] || { echo "Not prepared yet: pass your .wbfs/.iso/.rvz path once."; exit 1; }

# The North American executable matches the European one the port was made
# on everywhere the port touches (see docs/na-vs-pal.md); report it anyway.
"$PY" "$ROOT/tools/dol_id.py" build/extract/sys/main.dol

"$PY" tools/sigmatch.py build/extract/sys/main.dol --dsy "$DOLPHIN/totaldb.dsy" --out build/sig_guess.tsv
"$PY" tools/names.py build/extract/sys/main.dol
"$PY" -m wiikit.recomp build/extract/sys/main.dol --out build/recomp \
    --symbols build/names.tsv --hooks tools/tls-hooks.txt
cmake -S build/recomp -B build/recomp-build -G Ninja -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS_RELEASE=-O1 -DWIIKIT_EXTRA="$PWD/tools/tls.cmake"
ninja -C build/recomp-build

echo
echo "Built: $BUILD/recomp-build/wiiboot"
echo "Run:   $ROOT/scripts/run-linux.sh"
