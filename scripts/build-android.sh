#!/usr/bin/env bash
# Build the Android app (arm64) after scripts/build-linux.sh has prepared the game.
# The APK contains code made from your disc: it stays on this PC and your own devices, never on GitHub.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; T="$(dirname "$ROOT")/android-tools"
P="$ROOT/upstream/pc-thelaststory"; B="$P/build/android"; OUT="$ROOT/build/android"
NDK="$T/android-ndk-r27d"; SDK="$T/sdk/build-tools/android-15"; JAR="$T/sdk/platforms/android-35/android.jar"
SDL="$T/sdl-prefix"; SDLJAR="$SDL/share/java/SDL3/SDL3-3.4.22.jar"
export JAVA_HOME="$T/jdk"; export PATH="$ROOT/.venv/bin:$JAVA_HOME/bin:$PATH"
[ -f "$P/build/extract/image.txt" ] || { echo "Run scripts/build-linux.sh first."; exit 1; }

mkdir -p "$ROOT/.cache/gl-include/GL"; cp -n /usr/include/GL/glcorearb.h "$ROOT/.cache/gl-include/GL/" 2>/dev/null || true
cmake -S "$P/build/recomp" -B "$B" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-30 -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release \
    "-DCMAKE_CXX_FLAGS=-fsigned-char -ffp-contract=off -g0 -I$ROOT/.cache/gl-include" -DCMAKE_CXX_FLAGS_RELEASE=-O1 \
    "-DCMAKE_SHARED_LINKER_FLAGS=-Wl,-z,max-page-size=16384" \
    -DSDL3_DIR="$ROOT/android/cmake" -DSDL3_ANDROID="$SDL" -DWIIKIT_EXTRA="$P/tools/tls.cmake" > /dev/null
ninja -C "$B" wiiboot

rm -rf "${OUT:?}"; mkdir -p "$OUT"/{classes,dex,stage/lib/arm64-v8a,stage/assets/game/disc}
G="$OUT/stage/assets/game"; L="$OUT/stage/lib/arm64-v8a"; STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
"$STRIP" -o "$L/libmain.so" "$(find "$B" -name libmain.so | head -1)"
"$STRIP" -o "$L/libSDL3.so" "$SDL/lib/arm64-v8a/libSDL3.so"
cp -r "$P"/build/extract/{sys,disc,ticket.bin,tmd.bin,partition.txt} "$G/disc/"
cp -r "$P/build/fonts" "$P/build/recomp/symbols.tsv" "$P/tools/shaderlist.txt" "$G/"

javac -nowarn --release 11 -encoding UTF-8 -cp "$JAR:$SDLJAR" -d "$OUT/classes" "$ROOT"/android/app/java/io/github/regirex/typhoon/*.java
find "$OUT/classes" -name '*.class' -print0 | xargs -0 "$SDK/d8" --min-api 30 --lib "$JAR" --output "$OUT/dex" "$SDLJAR"
cp "$OUT/dex/classes.dex" "$OUT/stage/"
"$SDK/aapt2" link -I "$JAR" --manifest "$ROOT/android/app/AndroidManifest.xml" --min-sdk-version 30 --target-sdk-version 35 \
    --version-code "$(date +%y%m%d%H)" --version-name "$(date +%F)" -o "$OUT/raw.apk"
(cd "$OUT/stage" && zip -q -0 -r "$OUT/raw.apk" lib && zip -q -9 -r "$OUT/raw.apk" classes.dex assets)
"$SDK/zipalign" -P 16 -f 4 "$OUT/raw.apk" "$OUT/aligned.apk"

# A local signing key. Keep it: Android only updates the app (and keeps its saves) when the key is the same.
KEY="$(dirname "$ROOT")/android-signing.keystore"
[ -f "$KEY" ] || keytool -genkeypair -keystore "$KEY" -storetype PKCS12 -storepass android -alias typhoon \
    -keyalg RSA -keysize 2048 -validity 10000 -dname CN=typhoon 2>/dev/null
"$SDK/apksigner" sign --ks "$KEY" --ks-pass pass:android --out "$OUT/the-last-story.apk" "$OUT/aligned.apk"
"$SDK/apksigner" verify "$OUT/the-last-story.apk"
rm -rf "${OUT:?}"/{classes,dex,stage,raw.apk,aligned.apk}
ls -lh "$OUT/the-last-story.apk"
