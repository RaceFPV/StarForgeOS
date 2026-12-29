#!/bin/bash
# See README.md. Builds in a temporary directory.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
COMPAT="$ROOT/test/compat"
LEGACY="${1:-$ROOT/../starforge-legacy}"
[ -f "$LEGACY/src/multipilot/sf_link.cpp" ] || { echo "no starforge-legacy checkout at $LEGACY" >&2; exit 2; }
OUT="$(mktemp -d)"
trap 'kill $(jobs -p) 2>/dev/null; rm -rf "$OUT"' EXIT

build() {  # name, sanitizer flags
    local d="$OUT/$1" san="$2" f
    mkdir "$d"
    local host="-std=c++17 -O1 -g $san -DBOARD_ESP32_S3_DEVKITC=1 -DENABLE_LCD_UI=0 -DENABLE_BATTERY_MONITOR=0 -I$HERE/shim -I$COMPAT/host -I$COMPAT -I$ROOT/src"
    local node="-std=c++17 -O1 -g $san -DBOARD_ESP32_C5_XIAO=1 -I$COMPAT/node -I$COMPAT -I$LEGACY/src -Desp_timer_get_time=nodeTime"
    local jobs=()
    for f in "$ROOT"/src/{link/sf_link,session/session,settings/settings,web/web_server}.cpp \
             "$COMPAT/platform.cpp" "$HERE/server.cpp" "$HERE/httpd.cpp"; do
        g++ $host -c "$f" -o "$d/h_$(basename "$f" .cpp).o" & jobs+=($!)
    done
    for f in "$COMPAT/node.cpp" "$LEGACY"/src/multipilot/{sf_link,seat_engine,rh_node}.cpp; do
        g++ $node -c "$f" -o "$d/n_$(basename "$f" .cpp).o" & jobs+=($!)
    done
    for f in "${jobs[@]}"; do wait "$f"; done
    g++ $san "$d"/*.o -lpthread -o "$d/server"
}

port() {  # log file: wait for the server to listen
    for _ in $(seq 400); do
        sed -n 's/^PORT //p' "$1" | grep . && return
        sleep 0.1
    done
    echo "server did not start: $1" >&2
    cat "$1" >&2
    return 1
}

build asan "-fsanitize=address,undefined" & A=$!
build tsan "-fsanitize=thread" & T=$!
wait $A; wait $T
mkdir "$OUT/data"
for f in index.html app.js style.css; do
    cp "$ROOT/data/$f" "$OUT/data/"
    gzip -9kn "$OUT/data/$f"
done
export WEB_DATA="$OUT/data"

rc=0
mkfifo "$OUT/stop"
"$OUT/asan/server" race > "$OUT/race.log" 2>&1 &
# The sanitizer cannot map its shadow memory under recent kernels' randomisation.
TSAN_OPTIONS="exitcode=66" setarch -R "$OUT/tsan/server" threads < "$OUT/stop" > "$OUT/threads.log" 2>&1 & S=$!
exec 9> "$OUT/stop"   # the server runs until this closes
P=$(port "$OUT/race.log"); python3 "$HERE/check.py" race "$P" "$OUT/data" 9>&- & R=$!
P=$(port "$OUT/threads.log"); python3 "$HERE/check.py" threads "$P" "$OUT/data" || rc=1
exec 9>&-
wait $S || rc=1
if grep -q "WARNING: ThreadSanitizer" "$OUT/threads.log"; then
    rc=1
    echo "threads: $(grep -c "WARNING: ThreadSanitizer" "$OUT/threads.log") data race report(s):"
    grep "^SUMMARY" "$OUT/threads.log" | sort | uniq -c
    [ -z "$VERBOSE" ] || cat "$OUT/threads.log"
fi
wait $R || rc=1
if grep -qE "runtime error|AddressSanitizer" "$OUT/race.log"; then rc=1; cat "$OUT/race.log"; fi

if [ -d "$HERE/page/node_modules/jsdom" ] && node -e "process.exit(parseInt(process.versions.node) < 18 ? 1 : 0)" 2>/dev/null; then
    "$OUT/asan/server" fresh > "$OUT/fresh.log" 2>&1 &
    P=$(port "$OUT/fresh.log"); PORT="$P" node "$HERE/page/page.js" || rc=1
    if grep -qE "runtime error|AddressSanitizer" "$OUT/fresh.log"; then rc=1; cat "$OUT/fresh.log"; fi
else
    echo "page: SKIPPED - needs Node 18 or newer and 'npm ci' in test/web/page"
fi
[ $rc = 0 ] && echo "web: passed" || echo "web: FAILED"
exit $rc
