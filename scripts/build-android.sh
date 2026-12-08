#!/usr/bin/env bash
# Build a game's Android app (arm64; Vulkan, or OpenGL ES in its settings) after its Linux build has prepared the game.
#
#   scripts/build-android.sh                    # The Last Story: after scripts/build-linux.sh
#   scripts/build-android.sh pandora-tower      # Pandora's Tower: after pandora-tower/build.sh
#
# The APK contains code made from your disc: it stays on this PC and your own devices, never on GitHub.
# Each game is its own app (its own id, saves and settings); both can be on a device at once.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; T="$(dirname "$ROOT")/android-tools"
GAME="${1:-the-last-story}"
VULKAN=()                                     # The Last Story: OpenGL ES only for now
case "$GAME" in
the-last-story)
    P="$ROOT/upstream/pc-thelaststory"; BUILD="$P/build"
    PACKAGE=io.github.regirex.typhoon; LABEL="The Last Story"
    EXTRA="$P/tools/tls.cmake"; SHADERS="$P/tools/shaderlist.txt"; OPT=-O1
    [ -f "$BUILD/extract/image.txt" ] || { echo "Run scripts/build-linux.sh first."; exit 1; } ;;
pandora-tower)
    WORK="$(realpath -m "${WORK:-$(dirname "$ROOT")/pandora-tower}")"; BUILD="$WORK/build"
    PACKAGE=io.github.regirex.typhoon.pandora; LABEL="Pandora’s Tower"
    EXTRA="$ROOT/pandora-tower/pandora.cmake"; SHADERS="$ROOT/pandora-tower/shaderlist.txt"; OPT=-O2
    [ -f "$BUILD/extract/image.txt" ] && [ -d "$WORK/wiikit" ] || { echo "Run pandora-tower/build.sh first."; exit 1; }
    # The Android changes The Last Story's runtime has had since Pandora's Tower's was made (also in pandora-tower/build.sh)
    # the Vulkan patch sits on top of the Android one, so once it is in, the Android one is too
    git -C "$WORK/wiikit" apply --reverse --check "$ROOT/pandora-tower/wiikit-pandora-vulkan.patch" 2>/dev/null ||
    git -C "$WORK/wiikit" apply --reverse --check "$ROOT/pandora-tower/wiikit-pandora-android.patch" 2>/dev/null ||
        git -C "$WORK/wiikit" apply "$ROOT/pandora-tower/wiikit-pandora-android.patch"
    # Vulkan (also in pandora-tower/build.sh)
    git -C "$WORK/wiikit" apply --reverse --check "$ROOT/pandora-tower/wiikit-pandora-vulkan.patch" 2>/dev/null ||
        git -C "$WORK/wiikit" apply "$ROOT/pandora-tower/wiikit-pandora-vulkan.patch"
    ln -sfn "$ROOT/vulkan/vkgl.cpp" "$WORK/wiikit/runtime/"
    . "$ROOT/vulkan/fetch.sh"
    VULKAN=("-DWIIKIT_GLSLANG=$WIIKIT_GLSLANG" "-DWIIKIT_VULKAN_HEADERS=$WIIKIT_VULKAN_HEADERS"
            "-DWIIKIT_ADRENOTOOLS=$WIIKIT_ADRENOTOOLS") ;;
*) echo "Which game? the-last-story or pandora-tower"; exit 2 ;;
esac
B="$BUILD/android"; OUT="$ROOT/build/android/$GAME"
NDK="$T/android-ndk-r27d"; SDK="$T/sdk/build-tools/android-15"; JAR="$T/sdk/platforms/android-35/android.jar"
SDL="$T/sdl-prefix"; SDLJAR="$SDL/share/java/SDL3/SDL3-3.4.22.jar"
export JAVA_HOME="$T/jdk"; export PATH="$ROOT/.venv/bin:$JAVA_HOME/bin:$PATH"

mkdir -p "$ROOT/.cache/gl-include/GL"; cp -n /usr/include/GL/glcorearb.h "$ROOT/.cache/gl-include/GL/" 2>/dev/null || true
cmake -S "$BUILD/recomp" -B "$B" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-30 -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release \
    "-DCMAKE_CXX_FLAGS=-fsigned-char -ffp-contract=off -g0 -I$ROOT/.cache/gl-include" -DCMAKE_CXX_FLAGS_RELEASE=$OPT \
    "-DCMAKE_SHARED_LINKER_FLAGS=-Wl,-z,max-page-size=16384" \
    -DSDL3_DIR="$ROOT/android/cmake" -DSDL3_ANDROID="$SDL" -DWIIKIT_EXTRA="$EXTRA" "${VULKAN[@]}" > /dev/null
ninja -C "$B" wiiboot

rm -rf "${OUT:?}"; mkdir -p "$OUT"/{classes,dex,stage/lib/arm64-v8a,stage/assets/game/disc}
G="$OUT/stage/assets/game"; L="$OUT/stage/lib/arm64-v8a"; STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
"$STRIP" -o "$L/libmain.so" "$(find "$B" -name libmain.so | head -1)"
"$STRIP" -o "$L/libSDL3.so" "$SDL/lib/arm64-v8a/libSDL3.so"
# libadrenotools' hooks, for a Vulkan driver of the player's choice (Pandora's Tower); Android loads them from the lib folder
for h in main_hook hook_impl file_redirect_hook gsl_alloc_hook; do
    f="$(find "$B" -name "lib$h.so" | head -1)"; [ -z "$f" ] || "$STRIP" -o "$L/lib$h.so" "$f"
done
cp -r "$BUILD"/extract/{sys,disc,ticket.bin,tmd.bin,partition.txt} "$G/disc/"
cp -r "$BUILD/fonts" "$BUILD/recomp/symbols.tsv" "$G/"
cp "$SHADERS" "$G/shaderlist.txt"

# the app's Java: the shared part, and the game's own list of settings and names
javac -nowarn --release 11 -encoding UTF-8 -cp "$JAR:$SDLJAR" -d "$OUT/classes" \
    "$ROOT"/android/app/java/io/github/regirex/typhoon/*.java "$ROOT/android/games/$GAME/Game.java"
find "$OUT/classes" -name '*.class' -print0 | xargs -0 "$SDK/d8" --min-api 30 --lib "$JAR" --output "$OUT/dex" "$SDLJAR"
cp "$OUT/dex/classes.dex" "$OUT/stage/"
sed -e "s|@PACKAGE@|$PACKAGE|g" -e "s|@LABEL@|$LABEL|g" "$ROOT/android/app/AndroidManifest.xml.in" > "$OUT/AndroidManifest.xml"
"$SDK/aapt2" link -I "$JAR" --manifest "$OUT/AndroidManifest.xml" --min-sdk-version 30 --target-sdk-version 35 \
    --version-code "$(date +%y%m%d%H)" --version-name "$(date +%F)" -o "$OUT/raw.apk"
(cd "$OUT/stage" && zip -q -0 -r "$OUT/raw.apk" lib && zip -q -9 -r "$OUT/raw.apk" classes.dex assets)
"$SDK/zipalign" -P 16 -f 4 "$OUT/raw.apk" "$OUT/aligned.apk"

# A local signing key. Keep it: Android only updates the app (and keeps its saves) when the key is the same.
KEY="$(dirname "$ROOT")/android-signing.keystore"
[ -f "$KEY" ] || keytool -genkeypair -keystore "$KEY" -storetype PKCS12 -storepass android -alias typhoon \
    -keyalg RSA -keysize 2048 -validity 10000 -dname CN=typhoon 2>/dev/null
"$SDK/apksigner" sign --ks "$KEY" --ks-pass pass:android --out "$OUT/../$GAME.apk" "$OUT/aligned.apk"
"$SDK/apksigner" verify "$OUT/../$GAME.apk"
rm -rf "${OUT:?}"
ls -lh "$ROOT/build/android/$GAME.apk"
