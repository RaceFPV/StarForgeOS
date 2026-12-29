#!/bin/bash
# See README.md. Builds in a temporary directory.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
LEGACY="${1:-$ROOT/../starforge-legacy}"
[ -f "$LEGACY/src/multipilot/sf_link.cpp" ] || { echo "no starforge-legacy checkout at $LEGACY" >&2; exit 2; }
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT

HOST="-std=c++17 -O1 -g -fsanitize=address,undefined -DBOARD_ESP32_S3_DEVKITC=1 -DENABLE_LCD_UI=0 -DENABLE_BATTERY_MONITOR=0 -I$HERE/host -I$HERE -I$ROOT/src"
NODE="-std=c++17 -O1 -g -fsanitize=address,undefined -DBOARD_ESP32_C5_XIAO=1 -I$HERE/node -I$HERE -I$LEGACY/src -Desp_timer_get_time=nodeTime"
g++ $HOST -c "$ROOT/src/link/sf_link.cpp" -o "$OUT/h_link.o" &
g++ $HOST -c "$ROOT/src/session/session.cpp" -o "$OUT/h_session.o" &
g++ $HOST -c "$ROOT/src/settings/settings.cpp" -o "$OUT/h_settings.o" &
g++ $HOST -c "$HERE/platform.cpp" -o "$OUT/h_platform.o" &
g++ $HOST -c "$HERE/main.cpp" -o "$OUT/h_main.o" &
g++ $NODE -c "$HERE/node.cpp" -o "$OUT/n_glue.o" &
g++ $NODE -c "$LEGACY/src/multipilot/sf_link.cpp" -o "$OUT/n_link.o" &
g++ $NODE -c "$LEGACY/src/multipilot/seat_engine.cpp" -o "$OUT/n_engine.o" &
g++ $NODE -c "$LEGACY/src/multipilot/rh_node.cpp" -o "$OUT/n_rh.o" &
for job in $(jobs -p); do wait "$job"; done
g++ -fsanitize=address,undefined "$OUT"/*.o -lpthread -o "$OUT/compat"
"$OUT/compat"
