#!/bin/bash
# Build the host LCD simulator: the real src/ui/lcd_ui.cpp + the real LVGL
# (from the PlatformIO libdeps, compiled for the host with the project's
# lv_conf.h), rendering into the same 240x320 framebuffer as the board.
#
# Run from anywhere; run the binary from the repo root so shot paths resolve.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
BUILD="$HERE/build"
LVGL="${LVGL_DIR:-$ROOT/.pio/libdeps/esp32-s3-touch/lvgl}"

if [ ! -d "$LVGL/src" ]; then
    echo "LVGL not found at $LVGL" >&2
    echo "Run 'pio run -e esp32-s3-touch' once first (or set LVGL_DIR)." >&2
    exit 1
fi
mkdir -p "$BUILD/obj" "$BUILD/out"

# --- 1) LVGL as C, cached -----------------------------------------------------
if [ ! -f "$BUILD/liblvgl_sim.a" ] || [ "$HERE/build.sh" -nt "$BUILD/liblvgl_sim.a" ] \
   || [ "$ROOT/src/ui/lv_conf.h" -nt "$BUILD/liblvgl_sim.a" ]; then
    echo "compiling LVGL for the host (first run only)..."
    rm -rf "$BUILD/obj"
    mkdir -p "$BUILD/obj"
    find "$LVGL/src" -name '*.c' | sort | xargs -P 8 -I{} bash -c '
        LVGL="$0"; BUILD="$1"; CF="$2"; f="$3"
        o="$BUILD/obj/$(echo "$f" | sed "s|$LVGL/||; s|/|_|g; s|\.c$|.o|")"
        gcc $CF -c "$f" -o "$o"' \
        "$LVGL" "$BUILD" \
        "-g -O1 -std=gnu11 -Wno-unused-function -DLV_CONF_INCLUDE_SIMPLE -I$ROOT/src/ui -I$HERE/stubs" \
        {}
    ar rcs "$BUILD/liblvgl_sim.a" "$BUILD"/obj/*.o
fi

# --- 2) lcd_ui.cpp + sim_main.cpp (C++) ---------------------------------------
CXXFLAGS="-g -O1 -std=c++17 -DBOARD_ESP32_S3_TOUCH=1 -DLV_CONF_INCLUDE_SIMPLE
          -I$ROOT/src/ui -I$HERE/stubs -I$ROOT/src -I$LVGL"
g++ $CXXFLAGS -c "$ROOT/src/ui/lcd_ui.cpp" -o "$BUILD/lcd_ui.o"
g++ $CXXFLAGS "$HERE/sim_main.cpp" "$BUILD/lcd_ui.o" "$BUILD/liblvgl_sim.a" -o "$BUILD/lcdsim" -lm
echo "built $BUILD/lcdsim"
echo "run from the repo root:  tools/lcd_sim/build/lcdsim tools/lcd_sim/scripts/basic.txt"
