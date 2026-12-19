#!/usr/bin/env bash
# Build ShizukaProtect's native engine (libshizuka.so) on an arm64 Android phone (AndroidIDE /
# Termux), then optionally assemble the APK. There is ONE native library now — built from the
# project's own engine CMake, then linked into a JNI .so — so this is much simpler than a desktop
# NDK build. For desktop/CI, use Gradle + the NDK instead (see app/build.gradle.kts).
set -e
cd "$(dirname "$0")"
ANDROID_DIR=$(pwd)
ROOT=$(cd .. && pwd)                 # project root: has engine/ and the top-level CMakeLists.txt
ENGINE="$ROOT/engine"
OUT="$ANDROID_DIR/app/src/main/jniLibs/arm64-v8a"
LIBZ="${LIBZ:-/system/lib64/libz.so}"
AAPT2="${AAPT2:-$HOME/.androidide/aapt2}"

say() { printf '\033[1;33m==>\033[0m %s\n' "$*"; }
die() { printf '\033[1;31mERROR:\033[0m %s\n' "$*" >&2; exit 1; }

[ -f "$ENGINE/src/jni.cpp" ] && [ -f "$ROOT/CMakeLists.txt" ] \
    || die "Engine sources missing under $ROOT/engine — unpack the full project so engine/ and android/ sit side by side."

[ "$(uname -m)" = "aarch64" ] || [ -n "$ALLOW_ANY_ARCH" ] || die "This script is for arm64 (aarch64) phones. This device: $(uname -m)"
[ -f "$LIBZ" ] || die "System zlib not found: $LIBZ (override with LIBZ=…)"

if ! command -v clang++ >/dev/null 2>&1; then
    say "Installing clang (one time)"
    pkg install -y clang zlib || die "pkg install failed. Check your internet connection."
fi
command -v clang++ >/dev/null 2>&1 || die "clang++ not found"
TP=$(cd "$(dirname "$(readlink -f "$(command -v clang++)")")/.." && pwd)
if ! echo '#include <zlib.h>' | clang -E -x c - >/dev/null 2>&1; then
    say "Installing zlib headers"
    pkg install -y zlib || die "could not install zlib"
fi
command -v cmake >/dev/null 2>&1 || pkg install -y cmake || die "could not install cmake"
findlib() { find "$TP" -name "$1" 2>/dev/null | grep -E "aarch64|/lib/" | head -n 1; }

if [ -z "$SKIP_GRADLE" ]; then
    [ -x "$AAPT2" ] || die "AndroidIDE aapt2 not found: $AAPT2 · In the AndroidIDE terminal run: idesetup -c"
fi

# $PREFIX can be empty inside a script subshell on Termux; cmake / toolchain probing want it set.
export PREFIX="${PREFIX:-$TP}"
# Build dir must NOT live on /storage/emulated/0 (no symlink support); keep it in app-private storage.
WORK="${HOME:-$PREFIX/tmp}/.cache/shizuka-engine"
case "$WORK" in /storage/*|/sdcard/*) WORK="$PREFIX/tmp/shizuka-engine" ;; esac
rm -rf "$WORK"
mkdir -p "$WORK" "$OUT"

say "Configuring the engine (cmake)"
cmake -S "$ROOT" -B "$WORK/cmake" -DCMAKE_BUILD_TYPE=Release -DSHIZUKA_TESTS=OFF \
    -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ >"$WORK/cmake.log" 2>&1 \
    || { tail -n 30 "$WORK/cmake.log"; die "cmake configure failed (full log: $WORK/cmake.log)"; }

say "Building the engine core (static library)"
cmake --build "$WORK/cmake" --target shizuka -j4 >"$WORK/build.log" 2>&1 \
    || { tail -n 30 "$WORK/build.log"; die "engine build failed (full log: $WORK/build.log)"; }

LIBSHZ=$(find "$WORK/cmake" -name libshizuka.a | head -n 1)
LIBLUA=$(find "$WORK/cmake" -name liblua53.a | head -n 1)
[ -f "$LIBSHZ" ] && [ -f "$LIBLUA" ] || die "engine static libraries not produced"

say "Linking libshizuka.so (JNI entry Java_io_shizukaprotect_engine_Engine_call)"
CFLAGS="-O2 -fPIC -fvisibility=hidden -ffunction-sections -fdata-sections"
# jni.h comes from the Android sysroot (Termux/NDK) or from CPATH; $PREFIX/include is tried too.
JNIINC=""
[ -f "$PREFIX/include/jni.h" ] && JNIINC="-I$PREFIX/include"
clang++ $CFLAGS -std=c++17 -I"$ENGINE/src" $JNIINC -c "$ENGINE/src/jni.cpp" -o "$WORK/jni.o" \
    || die "could not compile jni.cpp (is jni.h on the include path? set CPATH to a dir with jni.h)"

LOGLIB=""
[ -f /system/lib64/liblog.so ] && LOGLIB="-llog"
LINK="-shared -Wl,-soname,libshizuka.so -Wl,-z,max-page-size=16384 -Wl,--gc-sections -Wl,--exclude-libs,ALL -s"
rm -f "$OUT/libshizuka.so" "$OUT/libc++_shared.so"
OBJS="$WORK/jni.o $LIBSHZ $LIBLUA"

linked=""
CXX_STATIC=$(findlib "libc++_static.a")
CXX_ABI=$(findlib "libc++abi.a")
if [ -n "$CXX_STATIC" ]; then
    if clang++ $LINK -nostdlib++ -o "$OUT/libshizuka.so" $OBJS "$CXX_STATIC" ${CXX_ABI:+"$CXX_ABI"} "$LIBZ" $LOGLIB 2>"$WORK/link-static.log"; then
        linked=static
        say "Linked (static libc++: $CXX_STATIC)"
    fi
fi
if [ -z "$linked" ] && clang++ $LINK -static-libstdc++ -o "$OUT/libshizuka.so" $OBJS "$LIBZ" $LOGLIB 2>"$WORK/link-static2.log"; then
    linked=static
    say "Linked (static libc++)"
fi
if [ -z "$linked" ]; then
    CXX_SHARED=$(findlib "libc++_shared.so")
    if [ -z "$CXX_SHARED" ]; then
        say "Installing the shared libc++"
        pkg install -y libc++ >/dev/null 2>&1 || true
        CXX_SHARED=$(findlib "libc++_shared.so")
    fi
    if clang++ $LINK -o "$OUT/libshizuka.so" $OBJS "$LIBZ" $LOGLIB 2>"$WORK/link-shared.log"; then
        linked=shared
        [ -n "$CXX_SHARED" ] && cp "$CXX_SHARED" "$OUT/libc++_shared.so"
        say "Linked (shared libc++: ${CXX_SHARED:-system})"
    else
        cat "$WORK"/link-*.log 2>/dev/null | tail -n 20
        die "link failed"
    fi
fi
chmod 644 "$OUT/libshizuka.so"

if command -v llvm-readelf >/dev/null 2>&1; then
    # Fail early if the engine picked up a dependency that cannot load inside an APK.
    NEEDED=$(llvm-readelf -d "$OUT/libshizuka.so" | sed -n 's/.*Shared library: \[\(.*\)\]/\1/p' | tr '\n' ' ')
    say "Dependencies: $NEEDED"
    case " $NEEDED " in
        *" libz.so.1 "*) die "engine linked against Termux zlib; the system libz.so is required (set LIBZ=/system/lib64/libz.so)" ;;
    esac
    for lib in $NEEDED; do
        case "$lib" in
            libc.so|libm.so|libdl.so|libz.so|liblog.so|libc++_shared.so) ;;
            *) die "unexpected dependency: $lib (cannot be loaded inside an APK)" ;;
        esac
    done
    # Confirm the JNI entry point is exported.
    llvm-readelf --dyn-syms "$OUT/libshizuka.so" | grep -q "Java_io_shizukaprotect_engine_Engine_call" \
        || die "libshizuka.so does not export Java_io_shizukaprotect_engine_Engine_call"
fi
say "Ready: app/src/main/jniLibs/arm64-v8a/ ($(ls "$OUT" | tr '\n' ' '))"

[ -n "$SKIP_GRADLE" ] && exit 0

say "Building the APK"
# AndroidIDE's aapt2 cannot load the newest platform android.jar; compile on-device against SDK 34.
# Change with: PHONE_COMPILE_SDK=35 bash build-on-phone.sh
bash ./gradlew assembleGithubDebug -Pandroid.aapt2FromMavenOverride="$AAPT2" \
    -Pshizuka.compileSdk="${PHONE_COMPILE_SDK:-34}" "$@"
APK="$ANDROID_DIR/app/build/outputs/apk/github/debug/app-github-debug.apk"
[ -f "$APK" ] || die "APK was not produced"
DEST=/storage/emulated/0/Download/ShizukaProtect.apk
if cp "$APK" "$DEST" 2>/dev/null; then
    say "APK: $DEST"
else
    say "APK: $APK"
fi
