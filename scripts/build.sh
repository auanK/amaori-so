#!/bin/sh
set -e

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
SYSROOT="${SYSROOT:-$HOME/r36h-sysroot}"
EXTRA_SYSROOT="${EXTRA_SYSROOT:-$HOME/ports/sysroot-extra}"
AMAORI_DIR="${AMAORI_DIR:-$(dirname "$ROOT_DIR")/amaori}"
OUT_DIR="${OUT_DIR:-$ROOT_DIR/build}"
CXX="$ROOT_DIR/toolchain/zig-cxx.sh"
STRIP="${STRIP:-llvm-strip}"

mkdir -p "$OUT_DIR"

if [ ! -d "$SYSROOT/usr/include" ]; then
    echo "ERROR: SYSROOT not found at $SYSROOT" >&2
    exit 1
fi

export SYSROOT

echo ">>> Building amaori-hw..."
"$CXX" -std=c++23 -O2 -Wall -Wextra -I"$SYSROOT/usr/include" \
    -c "$ROOT_DIR/src/amaori-hw.cpp" -o "$OUT_DIR/amaori-hw.o"
"$CXX" "$OUT_DIR/amaori-hw.o" -L"$SYSROOT/usr/lib/aarch64-linux-gnu" \
    -o "$OUT_DIR/amaori-hw"
"$STRIP" --strip-all "$OUT_DIR/amaori-hw"

echo ">>> Building amaori-retro..."
"$CXX" -std=c++23 -O2 -Wall -Wextra -DSDL_MAIN_HANDLED \
    -I"$SYSROOT/usr/include/SDL2" -I"$SYSROOT/usr/include" \
    -c "$ROOT_DIR/src/amaori-retro.cpp" -o "$OUT_DIR/amaori-retro.o"
"$CXX" "$OUT_DIR/amaori-retro.o" -L"$SYSROOT/usr/lib/aarch64-linux-gnu" \
    -Wl,--allow-shlib-undefined -lSDL2 -ldl \
    -o "$OUT_DIR/amaori-retro"
"$STRIP" --strip-all "$OUT_DIR/amaori-retro"

echo ">>> Building amaori-music..."
MIX_LIBDIR="$(dirname "$(find "$EXTRA_SYSROOT" "$SYSROOT" -name 'libSDL2_mixer*.so*' 2>/dev/null | head -n 1)")"
if [ -z "$MIX_LIBDIR" ] || [ "$MIX_LIBDIR" = "." ]; then
    echo "ERROR: libSDL2_mixer not found in $EXTRA_SYSROOT or $SYSROOT" >&2
    exit 1
fi
"$CXX" -std=c++23 -O2 -Wall -Wextra -DSDL_MAIN_HANDLED \
    -I"$EXTRA_SYSROOT/usr/include/SDL2" -I"$SYSROOT/usr/include/SDL2" -I"$SYSROOT/usr/include" \
    -c "$ROOT_DIR/src/amaori-music.cpp" -o "$OUT_DIR/amaori-music.o"
"$CXX" "$OUT_DIR/amaori-music.o" -L"$MIX_LIBDIR" -L"$SYSROOT/usr/lib/aarch64-linux-gnu" \
    -Wl,--allow-shlib-undefined -lSDL2 -lSDL2_image -lSDL2_ttf -lSDL2_mixer \
    -o "$OUT_DIR/amaori-music"
"$STRIP" --strip-all "$OUT_DIR/amaori-music"

echo ">>> Building amaori-rlvm-pad..."
"$CXX" -std=c++23 -O2 -Wall -Wextra -DSDL_MAIN_HANDLED \
    -I"$SYSROOT/usr/include/SDL2" -I"$SYSROOT/usr/include" \
    -c "$ROOT_DIR/src/amaori-rlvm-pad.cpp" -o "$OUT_DIR/amaori-rlvm-pad.o"
"$CXX" "$OUT_DIR/amaori-rlvm-pad.o" -L"$SYSROOT/usr/lib/aarch64-linux-gnu" \
    -Wl,--allow-shlib-undefined -lSDL2 \
    -o "$OUT_DIR/amaori-rlvm-pad"
"$STRIP" --strip-all "$OUT_DIR/amaori-rlvm-pad"

echo ">>> Building rlvm-fs.so..."
"$CXX" -shared -fPIC -O2 -Wall -Wextra \
    -o "$OUT_DIR/rlvm-fs.so" "$ROOT_DIR/src/rlvm-fs.cpp" -ldl
"$STRIP" --strip-unneeded "$OUT_DIR/rlvm-fs.so"

rm -f "$OUT_DIR"/*.o

echo ">>> Generating black boot logo..."
python3 "$ROOT_DIR/scripts/make-logo.py" "$OUT_DIR/logo.bmp"

if [ -f "$AMAORI_DIR/CMakeLists.txt" ] && [ "${SKIP_FRONTEND:-0}" != "1" ]; then
    echo ">>> Building Amaori frontend ($AMAORI_DIR)..."
    cmake -S "$AMAORI_DIR" -B "$OUT_DIR/amaori-cmake" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_TESTING=OFF \
        -DCMAKE_TOOLCHAIN_FILE="$ROOT_DIR/toolchain/r36h-toolchain.cmake" >/dev/null
    cmake --build "$OUT_DIR/amaori-cmake"
    cp "$OUT_DIR/amaori-cmake/amaori" "$OUT_DIR/amaori"
    "$STRIP" --strip-all "$OUT_DIR/amaori"
fi

ls -lh "$OUT_DIR/amaori-hw" "$OUT_DIR/amaori-retro" "$OUT_DIR/amaori-music" "$OUT_DIR/logo.bmp"
[ -f "$OUT_DIR/amaori" ] && ls -lh "$OUT_DIR/amaori" || true
