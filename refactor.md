# Refactor handoff (temporary - delete before merging to main)

For an AI or person reviewing branch `refactor`. Base: `main` at `e77e40d`
(4.0.0-alpha.6). The refactor is commit `7ac87c2`; the last commit on the branch
closes the gaps an earlier version of this file listed.

**Status: builds and passes every host check. Never run on real hardware.**
Read `AGENTS.md` first; its rules apply and were updated here.

## The request

The owner asked to: refactor as much as possible, consolidate code, keep config
in one place, stay fully working and compatible with `starforge-legacy` (the C5
daughterboard firmware, a separate repo; treat it as read-only), make the Wi-Fi
and web code fast, clean and stable, and raise anything very concerning.

## Where things went

| Was | Now |
|---|---|
| Pin globals in `config_globals.h` / `main.cpp`, scattered constants | `src/config/config.h` (board/build), `src/config/limits.h` (product limits) |
| `settings_manager.*`, `user_prefs.*` | `src/settings/settings.*`; same `sfos` NVS keys |
| Brightness in SPIFFS `/brightness.txt` | NVS `lcd_bright`; the old file is still read as a fallback |
| 12 route wrappers, 32 KB response buffer + 8.8 KB of rows | Route table, one 4 KB buffer, `HttpRequest::stream()` |
| if-chain in `api::dispatch()` | `detail::kHandlers[]` in `web_api.h` |
| Inline script in `index.html` | `data/app.js`, close to a full rewrite |
| Plain web files | `scripts/gzip_data.py` adds `.gz` twins to the SPIFFS image at build time |

## Bugs fixed

- **Panic halted the board** until power-cycled; now reboots (`sdkconfig.defaults`).
- **No laps after the node's 32-bit microsecond clock wrapped** (71.6 min):
  signed comparison in `lap_timer.h`.
- **Node reboot inside the 3 s loss timeout lost the thresholds**: only the seat
  table was re-sent. See `Session::nodeRestarted()`. Found by `test/compat`.
- **The same reboot in C5MK mode stopped lap counting for good**: the host kept
  lap baselines from the node's old clock. `SfLinkSnapshot::node_boots` now tells
  Session to rebase. Found by racing C5MK in `test/compat`.
- **Spurious "daughterboard lost"**: unsigned subtraction against a timestamp from
  another task. See `sflink::silentMs()`.
- **LVGL was called from three tasks unlocked**: `LcdUI::mutex()`.
- **Laps, race state, thresholds, saved settings and the battery reading were
  shared across tasks unlocked**: `Guard` and `change_mu_` in `session.cpp`, one
  mutex in `settings.cpp`, `battery_mu_` in the web server. The thread sanitizer
  gave 53 reports before the last of these and none after.
- **`vTaskDelay(pdMS_TO_TICKS(5))` is 0 ticks at 100 Hz**, so loops spun:
  `hal_delay_ms()` rounds up; the main loop sleeps one tick per pass.
- **HTTP**: split POST bodies were truncated, a POST with a query string got 404,
  a stalled client could block a send for 30 s.
- **Page**: stuck on "Connecting..." after one failed poll; a pilot switch did not
  refetch laps.

## Behaviour changes to agree with

- `LapTimer::history()` returns the **newest** N laps. It returned the oldest, and
  a test pinned that; the test was changed on purpose.
- `/api/laps` keeps real lap numbers once older laps drop out of the 50-lap window.
- The export streams the whole RSSI trace instead of about 850 samples. Once the
  ring is full, the oldest 1/16 is skipped.
- The generic S3 board's boot banner says `ESP32-S3-DevKitC-1`, not
  `Generic ESP32`; `flash_web/index.html` has the matching pattern. An older
  deployed flasher will ask the user to pick a board.
- Wi-Fi buffers, TCP windows and socket count went up (`sdkconfig.defaults`).

## What was verified

| Check | Result |
|---|---|
| `pio test -e native` | 119/119 |
| `test/compat/run.sh [path/to/starforge-legacy]` | pass |
| `test/web/run.sh [path/to/starforge-legacy]` (endpoints, thread sanitizer, page) | pass |
| `tools/lcd_sim/build.sh`, then `lcdsim` with `selfcheck.txt` and `goldens.txt` | pass, goldens unchanged |
| `pio run` for all 7 envs, from clean copies | pass |
| `buildfs` for esp32-s3-touch and jc2432w328c | pass |
| `python3 tools/check_board_matrix.py` | pass |

`test/compat` links the real `SfLink` + `Session` + `settings` with the real legacy
`SfLinkNode` + `SeatEngine` over a simulated UART, and races both the binary and
the C5MK protocol. The radio sampler is a stub.

`test/web` serves the real `web_server.cpp` behind a stand-in for ESP-IDF's HTTP
server. The page part needs Node 18+ and `npm ci` in `test/web/page`; without them
it says SKIPPED. No real browser, lwIP or Wi-Fi is involved, and neither
`test/web` nor `test/compat` runs in CI, because both need the legacy checkout.

## Where to look hardest

1. `src/session/session.cpp`: `Guard` is a spinlock, so nothing that blocks may run
   under it. `change_mu_` is taken before it, never inside it.
2. Lock order: `LcdUI::mutex()`, then `change_mu_`, then the settings mutex or the
   link mutex, or the `Guard`. Confirm nothing takes them the other way round. The
   sanitizer run calls Session from a stand-in touchscreen thread; the LVGL code
   itself is not in it.
3. `src/platform/http_request.h`: `stream()` failure paths, and closing the socket
   by returning `ESP_FAIL`. Clearing the trace during a download cuts it off.
4. Heap on ESP32-C3 and JC2432W328C with four clients: larger Wi-Fi/TCP buffers
   against about 39 KB of static RAM saved. Not measured.
5. `src/link/sf_link.cpp`: bytes and timings on the wire are meant to be unchanged.
   Compare with `main`.
6. `data/app.js`: review as a new file.

## Known issues, deliberately left

- The AP is open by default and the API has no login. `WIFI_AP_PASSWORD` is
  compile-time only.
- Default thresholds are 120/100, while the notes in this repo put the idle floor
  near 118, so an uncalibrated board may never release a pass.
- Laps over 65.535 s clamp (`uint16_t`, pinned by `test_lap_clamps_long_gap`).
- The race arms after "GO!": 0.6 s on the LCD, 1.1 s on the web.
- `/api/calibrate` blocks the single HTTP task for about 2 s.
- `test/*.md` and `test/run_tests*` describe suites that no longer exist. The owner
  has not decided whether to delete them.

## Before building

Generated `sdkconfig.<env>` files are gitignored and **override**
`sdkconfig.defaults`. Delete them or the old crash and Wi-Fi settings stay:

```bash
rm -f sdkconfig.esp32-* sdkconfig.esp32dev sdkconfig.jc2432w328c sdkconfig.nuclearcounter
```

Keep `sdkconfig.defaults*` and `sdkconfig.s3-touch`; those are tracked. Flash the
filesystem image as well as the firmware.

Do not start several PlatformIO builds at once unless every tool is installed:
parallel installs collided here twice. One at a time always worked.

## Still needs the bench

- Several phones at once, one walking out of range mid-race.
- A real race, including unplugging and reconnecting the daughterboard.
- Touch response, and brightness surviving a reboot.
- Free heap on the C3 and JC2432W328C under load.
- An induced panic, to confirm the reboot.
