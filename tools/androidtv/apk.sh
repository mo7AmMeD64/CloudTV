#!/usr/bin/env bash
# The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user.
# Builds the CloudTV Android TV APK into dist/: ONE APK holding both library sets (64-bit arm64-v8a and 32-bit
# armeabi-v7a); Android installs the one the device runs.
# Usage: tools/androidtv/apk.sh [debug|release]   (after tools/build.sh atv-arm64 AND tools/build.sh atv-armv7: one target
# per run of build.sh; the APK carries both, and stops when either is older than the code)
set -euo pipefail

MODE="${1:-debug}"
case "$MODE" in
  debug|release) ;;
  *) echo "usage: $0 [debug|release]" >&2; exit 2 ;;
esac
TASK="assemble$(tr '[:lower:]' '[:upper:]' <<< "${MODE:0:1}")${MODE:1}"

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
PHONE="$ROOT/androidtv"
TOOLS="${ORIGIN_BUILD:-$HOME/origin-build}/android"
KEYS="$TOOLS/keys"
PROPS="$KEYS/tv.properties"

# the SDK the caller points at, else the private build folder's
export ANDROID_HOME="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$TOOLS/sdk}}"
export ANDROID_SDK_ROOT="$ANDROID_HOME"
GRADLE="$PHONE/gradlew"

[ -d "$ANDROID_HOME" ] || { echo "error: Android SDK not found at $ANDROID_HOME" >&2; exit 1; }
[ -x "$GRADLE" ] || { echo "error: Gradle wrapper not found at $GRADLE" >&2; exit 1; }

# Gradle 9 / AGP 9 run on JDK 17-23: JAVA_HOME when it is one, else java from PATH.
jdk_major() {
  "$1/bin/java" -version 2>&1 | sed -n 's/.*version "\([0-9]*\).*/\1/p' | head -1
}
JDK=""
if [ -n "${JAVA_HOME:-}" ] && [ -x "$JAVA_HOME/bin/java" ]; then
  major="$(jdk_major "$JAVA_HOME")"
  if [ "$major" -ge 17 ] && [ "$major" -le 23 ]; then JDK="$JAVA_HOME"; fi
fi
if [ -z "$JDK" ]; then
  J="$(command -v java || true)"
  [ -n "$J" ] || { echo "error: no java found (set JAVA_HOME to a JDK 17-23)" >&2; exit 1; }
  major="$("$J" -version 2>&1 | sed -n 's/.*version "\([0-9]*\).*/\1/p' | head -1)"
  if [ -n "$major" ] && [ "$major" -ge 17 ] && [ "$major" -le 23 ]; then JDK="$("$J" -XshowSettings:properties -version 2>&1 | sed -n 's/^ *java.home = //p' | head -1)"; fi
fi
[ -n "$JDK" ] || { echo "error: no JDK 17-23 found (set JAVA_HOME)" >&2; exit 1; }
export JAVA_HOME="$JDK"
echo "JDK: $JAVA_HOME"

# Local SDK location for Gradle (never committed).
printf 'sdk.dir=%s\n' "$ANDROID_HOME" > "$PHONE/local.properties"

# Native libraries: one set per ABI, extracted by Gradle (useLegacyPackaging).
JNI="$PHONE/app/src/main/jniLibs"
for ABI in arm64-v8a armeabi-v7a; do
  mkdir -p "$JNI/$ABI"
  rm -f "$JNI/$ABI"/*.so
  B="$ROOT/build/atv-$ABI"
  [ -f "$B/libmain.so" ] || { echo "error: $ABI not built ($B/libmain.so): run tools/build.sh atv-arm64 and tools/build.sh atv-armv7 first, the APK carries both" >&2; exit 1; }
  NEWER=$(find "$ROOT/src" "$ROOT/tools/build.sh" -newer "$B/libmain.so" \( -name '*.c' -o -name '*.h' -o -name '*.m' -o -name build.sh \) 2>/dev/null | head -1)
  [ -z "$NEWER" ] || { echo "error: $ABI's libmain.so is older than ${NEWER#$ROOT/}: run tools/build.sh atv-$([ $ABI = arm64-v8a ] && echo arm64 || echo armv7) (build.sh builds one target per run)" >&2; exit 1; }
  for f in "$B/deps/lib/libSDL2.so" "$B/deps/lib/libcurl.so" "$B/libmain.so"; do
    if [ -f "$f" ]; then
      cp "$f" "$JNI/$ABI/"
    else
      echo "warning: missing $f" >&2
    fi
  done
  # the torrent engine (tools/build-engine.sh android-arm64 / android-armv7): optional, torrents need it
  if [ -f "$B/libsbengine.so" ]; then cp "$B/libsbengine.so" "$JNI/$ABI/"; else echo "note: no $B/libsbengine.so (torrents will not play)" >&2; fi
  # the converter (tools/build-ffmpeg.sh atv-arm64 / atv-armv7): Dolby Vision profile 7 as 8.1, the local HLS conversion
  if [ -f "$B/libsbdts.so" ]; then cp "$B/libsbdts.so" "$JNI/$ABI/"; else echo "note: no $B/libsbdts.so (no Dolby Vision conversion)" >&2; fi
  # the seek-preview decoder (tools/androidtv/build-prev.sh): packed as LG's build carries its decoders (decided 2026-11-11);
  # SB_PREVIEW_LIB=0 leaves it out (no previews, their setting hidden), as LG's packaging without SBD_PREVIEW
  rm -f "$JNI/$ABI/libsbprev.so"
  if [ "${SB_PREVIEW_LIB:-1}" = 1 ]; then PL="$ROOT/build/atv-prev/$ABI/libsbprev.so"; if [ -f "$PL" ]; then cp "$PL" "$JNI/$ABI/"; else echo "note: no $PL (run tools/androidtv/build-prev.sh)" >&2; fi; fi
done

# Every library loads on Android 6 (API 23, the app's minimum): nothing it needs may be missing from that system's
# own libraries (kept in the private build folder: android/api23/lib, lib64; else the NDK's own API 23 stubs)
OLD="$TOOLS/api23"
case "$(uname -s)" in Darwin) NDKHOST=darwin-x86_64 ;; Linux) NDKHOST=linux-x86_64 ;; *) echo "unsupported host" >&2; exit 1 ;; esac
NM="$ANDROID_HOME/ndk/27.2.12479018/toolchains/llvm/prebuilt/$NDKHOST/bin"
for ABI in arm64-v8a armeabi-v7a; do
  sys="$OLD/$([ $ABI = arm64-v8a ] && echo lib64 || echo lib)"
  ls "$sys"/*.so >/dev/null 2>&1 || sys="$NM/../sysroot/usr/lib/$([ $ABI = arm64-v8a ] && echo aarch64-linux-android || echo arm-linux-androideabi)/23"   # (no system copy: the NDK's own Android 6.0 (API 23) libraries, what that system offers)
  ls "$sys"/*.so >/dev/null 2>&1 || { echo "error: no Android 6 reference for $ABI" >&2; exit 1; }
  # (|| true below: the NDK keeps a text file named libc++.so beside its libraries)
  defs=$(mktemp); for f in "$sys"/*.so "$JNI/$ABI"/*.so; do "$NM/llvm-nm" -D --defined-only --format=just-symbols "$f" 2>/dev/null || true; done | sed 's/@.*//' | sort -u > "$defs"
  for f in "$JNI/$ABI"/*.so; do
    miss=$("$NM/llvm-readelf" --dyn-syms "$f" | awk '$7=="UND" && $5!="WEAK" {print $8}' | sed 's/@.*//' | grep -v '^$' | sort -u | comm -23 - "$defs" | tr '\n' ' ' || true)
    [ -z "$miss" ] || { echo "error: $(basename "$f") ($ABI) needs what Android 6 lacks: $miss" >&2; rm -f "$defs"; exit 1; }
  done; rm -f "$defs"
done

# Release signing: the existing key (never a new one). The build takes SB_KEYSTORE/SB_KEYSTORE_PASSWORD/
# SB_KEY_ALIAS/SB_KEY_PASSWORD, or the kept ~/origin-build/android/keys/tv.properties.
if [ "$MODE" = release ] && [ -z "${SB_KEYSTORE:-}" ] && [ ! -f "$PROPS" ]; then
  echo "error: no release key. Set SB_KEYSTORE, SB_KEYSTORE_PASSWORD, SB_KEY_ALIAS and SB_KEY_PASSWORD" >&2
  echo "       (the key is /storage/emulated/0/Download/cloud3-signing/cloud3-release.jks, alias cloud3), or keep a" >&2
  echo "       tv.properties at $PROPS" >&2
  exit 1
fi

"$GRADLE" -p "$PHONE" "$TASK" --console=plain

VERSION="${SB_VERSION:-$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' "$ROOT/pkg/appinfo.json")}"   # (the TV app's version: one train)
OUTDIR="$PHONE/app/build/outputs/apk/$MODE"
GITREV=$(git -C "$ROOT" rev-parse --short=10 HEAD 2>/dev/null || echo unknown)$(git -C "$ROOT" diff --quiet HEAD -- src 2>/dev/null || echo +)
for ABI in arm64-v8a armeabi-v7a; do D="$ROOT/dist/dbg/$GITREV/$ABI"; mkdir -p "$D"; for f in libmain.dbg.so libsbengine.dbg.so; do [ -f "$ROOT/build/atv-$ABI/$f" ] && cp "$ROOT/build/atv-$ABI/$f" "$D/"; done; done   # (a crash's addresses named from these: getlogs.js)
SRC=""; for f in "$OUTDIR/app-$MODE.apk" "$OUTDIR/app-$MODE-unsigned.apk"; do [ -f "$f" ] && { SRC="$f"; break; }; done
[ -n "$SRC" ] || { echo "error: no APK found in $OUTDIR" >&2; exit 1; }
# both library sets, the same files in each (an APK missing one would install and fail on half of the devices)
L64=$(unzip -Z1 "$SRC" | sed -n 's#^lib/arm64-v8a/##p' | sort | tr '\n' ' '); L32=$(unzip -Z1 "$SRC" | sed -n 's#^lib/armeabi-v7a/##p' | sort | tr '\n' ' ')
[ -n "$L64" ] && [ "$L64" = "$L32" ] || { echo "error: the APK's library sets differ: arm64-v8a [$L64] armeabi-v7a [$L32]" >&2; exit 1; }
[ -z "$(unzip -Z1 "$SRC" | grep '^lib/' | grep -vE '^lib/(arm64-v8a|armeabi-v7a)/')" ] || { echo "error: the APK carries another processor's libraries" >&2; exit 1; }
mkdir -p "$ROOT/dist"; rm -f "$ROOT/dist/cloudtv-androidtv-"*"-$MODE.apk"
DEST="$ROOT/dist/cloudtv-androidtv-$VERSION-$MODE.apk"; cp "$SRC" "$DEST"
echo "APK: $DEST ($(ls -lh "$DEST" | awk '{print $5}')), both processors: $L64"
# a release: signed, checked, and the files as published (cloudtv-androidtv-<x.y.z>.apk is what update.c reads)
if [ "$MODE" = release ]; then
  APKSIGNER="$(ls -d "$ANDROID_HOME"/build-tools/*/apksigner 2>/dev/null | sort -V | tail -1 || true)"
  [ -x "$APKSIGNER" ] || { echo "error: apksigner not found under $ANDROID_HOME/build-tools" >&2; exit 1; }
  "$APKSIGNER" verify --print-certs "$DEST" >/dev/null || { echo "error: $DEST is not signed" >&2; exit 1; }
  P="$ROOT/dist/publish"; mkdir -p "$P"; cp "$DEST" "$P/cloudtv-androidtv-$VERSION.apk"; echo "to publish: $P/cloudtv-androidtv-$VERSION.apk"
fi
