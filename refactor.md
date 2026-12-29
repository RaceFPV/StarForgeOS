# Refactor handoff (temporary - delete before merging to main)

For an AI or person reviewing branch `refactor`. Base: `main` at `e77e40d`
(4.0.0-alpha.6). The work is commit `7ac87c2`; this file was added after it.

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
- **Spurious "daughterboard lost"**: unsigned subtraction against a timestamp from
  another task. See `sflink::silentMs()`.
- **LVGL was called from three tasks unlocked**: `LcdUI::mutex()`.
- **Lap timers and the RSSI ring were read across tasks unlocked**: `Guard` in
  `session.cpp`.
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
| `tools/lcd_sim/build.sh`, then `lcdsim` with `selfcheck.txt` and `goldens.txt` | pass, goldens unchanged |
| `pio run` for all 7 envs, from clean copies | pass |
| `buildfs` for esp32-s3-touch and jc2432w328c | pass |
| `python3 tools/check_board_matrix.py` | pass |

`test/compat` links the real `SfLink` + `Session` + `settings` with the real legacy
`SfLinkNode` + `SeatEngine` over a simulated UART. It covers the binary (sflink)
protocol only: the radio sampler is a stub and C5MK mode is not raced.

The real `web_server.cpp` was also run on a PC behind an improvised
`esp_http_server` shim, with curl and the page in jsdom. That harness was
**not committed**, so those results cannot be reproduced from this branch. It used
no real browser, lwIP or Wi-Fi.

## Where to look hardest

1. `src/session/session.cpp`: `Guard` covers seats, lap timers and the RSSI ring,
   **not** `armed_`, `pending_arm_`, `race_start_ms_`, the threshold pairs or
   `selected_`, which HTTP/LCD tasks write and the main loop reads. In `update()`,
   `pending_arm_` is cleared after sending, so a start/stop landing in between is
   lost to the node. The legacy node only acknowledges ARM/DISARM (it reports
   passes regardless), so the impact should be small. Not fixed.
2. `src/settings/settings.cpp` has no lock, and HTTP and LCD tasks both write it.
   `WebServerManager::battery_` is likewise written by the main loop and read by
   the HTTP task.
3. Lock order: UI callbacks run holding `LcdUI::mutex()`, then take the Session
   guard or the link mutex. Confirm nothing takes them the other way round.
4. `src/platform/http_request.h`: `stream()` failure paths, and closing the socket
   by returning `ESP_FAIL`.
5. Heap on ESP32-C3 and JC2432W328C with four clients: larger Wi-Fi/TCP buffers
   against about 39 KB of static RAM saved. Not measured.
6. `src/link/sf_link.cpp`: bytes and timings on the wire are meant to be unchanged.
   Compare with `main`.
7. `data/app.js`: review as a new file.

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

Do not start the first C3 and C6 builds in parallel: two PlatformIO processes
installing the RISC-V toolchain at once left it broken here.

## Still needs the bench

- Several phones at once, one walking out of range mid-race.
- A real race, including unplugging and reconnecting the daughterboard.
- Touch response, and brightness surviving a reboot.
- Free heap on the C3 and JC2432W328C under load.
- An induced panic, to confirm the reboot.
