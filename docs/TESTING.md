# Testing

Three layers, because they answer different questions: a host unit suite, the
LCD simulator's scripted checks, and a build gate over every firmware
environment. Everything else needs the bench.

## 1. Host tests — pure logic, no hardware

```bash
pio test -e native
```

Runs in under a second (119 cases). This is the layer that should grow: anything
that can be expressed without a board belongs here, because it runs on every
change instead of on the bench.

The units are header-only precisely so they can be tested this way:

| Unit | Covers |
|---|---|
| `src/config/bands.h` | band/channel tables, nearest match, Raceband stepping |
| `src/config/settings_rules.h` | stored thresholds: v2 pair, v1 `threshold` migration, the single-number derivation (`thresholdsFromEnter`) and defaults |
| `src/config/config.h` (pins) | one `test_board_pins_*.cpp` per board env: the C5 link pins are in range, distinct, and do not collide with any board pin (`board_pin_checks.h`) |
| `src/session/lap_timer.h` | lap acceptance, minimum lap, best/last, history ring |
| `src/link/frame.h` | CRC-16, framing, decoder resync, message payload layouts |
| `src/link/c5mk_proto.h` | C5MK encode/decode, seat smoother, pass detector |
| `src/link/seat_health.h` | the untuned sentinel (level 1) |
| `src/web/calibration.h` | noise floor -> ENTER/EXIT, saturation, hysteresis; the gap equals `sf::kExitGap` |
| `src/web/json_writer.h` | bounded JSON append, escaping, truncation refusal |
| `src/web/web_api.h` | the web control API: validation, status codes, bodies, post-action coverage |
| `src/web/web_json.h` | /api/status, /api/laps, seat_laps, channels, rssi_history |
| `src/web/race_export.h` | race export JSON and CSV, buffer sizing |
| `src/hardware/battery_math.h` | ADC -> tenths of a volt, offset, percentage clamping |
| `src/settings/wifi_ap.h` | the AP SSID (`SFOS-XXXX`) and password rules |
| `data/index.html`, `data/app.js` | every handler and /api/ URL against the API registry |

The web page and the API are checked against each other in both directions by
`test_web_contract.cpp`: a control with no endpoint, or an endpoint the page
calls that is not in `api::kActions[]`, fails the host run. `docs/WEB_API.md`
is the human-readable side of the same table.

Adding a case: put it in `test/test_native/test_<unit>.cpp` and register it in
`test/test_native/main.cpp` (PlatformIO's Unity runner does not generate a
`main()` on the native platform).

Rules the lap timer encodes — these came out of real failures on the bench:

- the first armed crossing starts the clock, it is not a lap;
- a crossing sooner than `MIN_LAP_TIME_MS` is a bounce, and **does not move the
  baseline** (moving it is what makes the next lap suspiciously short);
- the baseline never moves backwards: a duplicate or out-of-order frame must not
  corrupt the lap in progress;
- crossings before the race starts belong to no lap;
- lap timing runs on the node's clock, so a slow UART cannot stretch a lap.

## Compatibility with the daughterboard firmware

```bash
test/compat/run.sh [path/to/starforge-legacy]
```

Links the real `SfLink` + `Session` with the real node code of a
`starforge-legacy` checkout over a simulated UART and clock: discovery, seat
table, thresholds, a race across the node's 71.6-minute clock wrap, a node reboot
and an unplugged node, then the same over the C5MK protocol. Run it after any change to `src/link` or `src/session`, on
either side.

## The web server and the page

```bash
test/web/run.sh [path/to/starforge-legacy]
```

Serves the real web server on a local socket: every endpoint after a long race, all
tasks at once under the thread sanitizer, and the real page in jsdom. See
[test/web/README.md](../test/web/README.md). Run it after any change to `src/web`,
`src/session`, `src/settings` or `data/`.

## 2. LCD simulator — scripted checks for the touchscreen

[`tools/lcd_sim/`](../tools/lcd_sim/README.md) compiles the real
`src/ui/lcd_ui.cpp` and LVGL for the host and drives it from a script: taps,
swipes, waits, fake session state (`pilots`, `rssi`, `thr`, `bat`, …), into the
same 240x320 framebuffer the board uses. It is a development tool, not part of
`pio test -e native`; build it once with `tools/lcd_sim/build.sh` (LVGL comes
from `.pio/libdeps`, so run `pio run -e esp32-s3-touch` first).

```bash
tools/lcd_sim/build/lcdsim tools/lcd_sim/scripts/selfcheck.txt   # must exit 0
tools/lcd_sim/build/lcdsim tools/lcd_sim/scripts/goldens.txt     # 5 golden screens
tools/lcd_sim/build/lcdsim tools/lcd_sim/scripts/basic.txt        # screenshots
```

- `expect page|text|notext|px|countdown|finish` and `waitfor MS …` fail the run
  (exit code 1). `golden NAME` compares a frame hash in
  `tools/lcd_sim/goldens/screens.txt`; `diff NAME [MAXPX]` counts changed pixels
  against a previous `shot`.
- `scripts/expect_fail.txt` is a deliberately failing script — its exit code
  must be 1.
- `labels`, `clicks` and `grid on` help when writing a script; `shot NAME` writes
  `build/out/NAME.bmp`. Full list: `tools/lcd_sim/README.md` or `lcdsim --help`.
- After a deliberate UI change, re-baseline with `golden NAME record` or
  `LCDSIM_UPDATE_GOLDENS=1 … scripts/goldens.txt`, and look at the screenshots.

## 3. Build gate — every environment

```bash
tools/build_all_envs.sh
```

Builds every `[env:*]` in `platformio.ini` — the list is read from the file, so
it cannot drift (7 firmware environments in 4.x). Run it before any commit that
touches shared code — an `esp32-c6` link failure had once been sitting there
because only three environments were being built.

## What still needs a bench

No host test or simulator can tell you whether the receiver hears a quad, or how
the touch panel feels. Those checks stay manual, and the C5VTX rig is the tool
for them:

- threshold calibration against a real noise floor (Measure noise floor, then
  fly);
- per-seat timing accuracy — one seat per run with `--own`, compare lap
  durations to the rig's truth crossings (a lap timer starts on the first
  crossing, so laps = crossings - 1);
- the panel itself: touch calibration, backlight, and how the swipes feel (the
  layout, values and tap targets are covered by `tools/lcd_sim`).

Thresholds and AGC must never be tuned from bench distances: racers fly 1-2 ft
away, not 2 in.

See `docs/TEST_AUDIT.md` for what cannot be host-tested and why.
