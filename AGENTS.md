# AGENTS.md

Guidance for AI coding agents working in this repository. It is a map of the
rules that are expensive to rediscover; the detail lives in `docs/`.

## What this is

StarForgeOS is the lap-timer **host** firmware for the Waveshare
ESP32-S3-Touch-LCD-2 (ESP-IDF, LVGL, touch, Wi-Fi AP, web UI). It times laps
from an RF receiver and serves a dashboard at `http://192.168.4.1` / `sfos.local`.

Two receiver paths exist:

- **C5 daughterboard** — an ESP32-C5 board (firmware in the separate
  `starforge-legacy` repo) on UART1 at 921600 baud, giving up to 8 seats with
  per-seat RSSI and pass events. This is the supported path going forward.
- **RX5808 on SPI** — a single-seat receiver bit-banged by `TimingCore`.

**RX5808 is retired as of v3.2.0** (the last release that supports it). After
that `main` becomes v4.0.0, C5-only; RX5808 security fixes go on the
`release/3.2` branch. Do not add RX5808-path features to `main`.

## Commands

| Task | Command |
|---|---|
| Host tests (required before any commit) | `pio test -e native` — under a second, no hardware |
| Build the C5 host | `pio run -e esp32-s3-touch` |
| Build every environment (required before pushing shared code) | `tools/build_all_envs.sh` — 20 envs |
| On-device suites (needs the board) | `pio test -e esp32-s3-touch` |
| Build the web filesystem image | `pio run -e esp32-s3-touch -t buildfs` |
| Run the flash from the CLI | `esptool -p <port> -b 921600 write-flash 0x0 bootloader.bin 0x8000 partitions.bin 0x10000 firmware.bin 0x290000 spiffs.bin` |

The page (`data/index.html`, `data/app.js`, `data/style.css`) lives in SPIFFS,
not in the app image: flashing `firmware.bin` alone leaves `/` answering
`index.html not found` while the API still works. On the S3-touch the SPIFFS
partition starts at `0x290000` — confirm with `esptool read_flash 0x8000 0xC00`
+ `gen_esp32part.py` rather than trusting a CSV.

PlatformIO's native env needs `framework =` blanked (the global `[env]` sets
`espidf`) and `test_build_src = no`; see `platformio.ini` `[env:native]`.
PlatformIO generates no `main()` there, so **every new native test must be
registered in `test/test_native/main.cpp` or it silently never runs.**

## Repo map

| Path | What |
|---|---|
| `src/main.cpp`, `src/standalone_mode.cpp` | wiring and orchestration; `StandaloneMode` owns the LCD |
| `src/timing_core.*` | single-seat SPI RX5808 engine + ADC/DMA; also the settings/threshold store |
| `src/session/session.*`, `src/session/lap_timer.h` | seat layer over the link (`SF_MULTIPILOT`); per-seat lap timing |
| `src/link/sf_link.*`, `frame.h`, `c5mk_proto.h`, `seat_health.h`, `receiver_policy.h`, `receiver_source.*` | C5 link: framing, two wire protocols (sflink / C5MK), seat routing |
| `src/ui/lcd_ui.*` | LVGL touch UI: pilot grid, pilot screen, settings; timer screen (RX5808 / pre-link) |
| `src/web/web_server.*`, `web_api.h`, `web_json.h`, `race_export.h`, `json_writer.h`, `calibration.h` | HTTP server; the control API and its registry; response formatters |
| `src/config/bands.h` | the only band/channel table (`A B E F R L`) |
| `src/hardware/`, `src/settings/`, `src/platform/` | board peripherals, NVS settings/prefs, HAL/SPIFFS/httpd wrappers |
| `data/` | the web page (SPIFFS) — `index.html`, `app.js`, `style.css` |
| `test/test_native/` | host tests (Unity) |
| `test/test_{lcd,wifi,hardware,timing}/` | on-device suites |
| `docs/` | `WEB_API.md`, `TESTING.md`, `TEST_AUDIT.md`, `RELEASING.md`, `DAUGHTERBOARD_PROTOCOL.md`, `C5_DAUGHTERBOARD.md`, `decisions/0001-session-layer.md` |

## Architecture rules

- **`TimingCore` is the single-seat engine and is not refactored to serve N
  seats.** `Session` sits above it (one seat in SPI mode, N on the C5 link).
  See `docs/decisions/0001-session-layer.md`.
- **`SF_MULTIPILOT` gates the seat layer, the link and the pilot UI.** It is set
  only for `BOARD_ESP32_S3_TOUCH`. Anything naming `Session`, `sessionOrGlobal()`
  or `SfLink` in `web_server.cpp` / `lcd_ui.cpp` must sit inside `#if
  SF_MULTIPILOT` — or the single-seat builds fail with `'Session' was not
  declared`. Declaration and definition must be under the *same* guard, or a
  build fails to link (`undefined reference`) or compile (`no declaration
  matches`). Check `nuclearcounter` (the canary) after touching a guard.
- **The receiver source is decided once** (a 1.5 s probe, or a saved preference
  in NVS `sfos/rx_src`) and never re-decided mid-session; a link that stops
  answering is reported *lost*, not silently replaced. The one exception:
  SPI → C5 promotion while nothing has been timed. Rules and tests live in
  `src/link/receiver_policy.h` / `test_receiver_policy.cpp`.
- **The band table is `src/config/bands.h` and nothing else.** Timing core, link
  defaults, LCD, web (`/api/get_channels`) all index it.
- **The web page is a client of the control API.** Every control has an entry in
  `api::kActions[]` (`src/web/web_api.h`); `WebServerManager` is the
  `api::Backend` and registers its POST routes from the same table. Responses
  are built by `web_json.h` / `race_export.h` formatters over a bounded
  `api::Writer` — an append that does not fit fails the request (500), it never
  truncates.
- **`SfLink` holds `mu_` for its whole `handleFrame` switch** — never call
  `send()` or `log_fmt` from inside it; both can block with the lock held and
  wedge every reader (symptom: task-watchdog backtrace in `Session::update` and
  `daughterboard lost (3001 ms)`). `Session` reads the link through **one**
  `snapshot()` at ~20 Hz, never field by field.

## Rules that came out of real failures

- **`ESP_LOGI`/`ESP_LOGW` compile to nothing on this board** (max log level is
  below INFO). Use `log_fmt()` / `log_line()` from `platform/hal.h`. A missing
  log line is never evidence on its own — the format string may just have been
  stripped.
- **LCD labels must be ASCII.** The bundled Montserrat fonts are ASCII-only, so
  a middle dot renders as a missing-glyph box. `grep -cP "[^\x00-\x7F]"
  src/ui/lcd_ui.cpp` must be 0.
- **Build tiles with `createElement`/`textContent`** — never `innerHTML +=` in an
  update path (it leaks nodes and drops scroll position). The lap list still
  assembles its rows with `innerHTML`; new code does not.
- **Bump `?v=` in `data/index.html` whenever `app.js` or `style.css` change** —
  and bump both together (`test_web_contract.cpp` asserts they match). The
  stylesheet and script are served `immutable` and `index.html` for 5 minutes,
  so a cached script outlives a flash unless the `?v=` moves.
- **A list that grows must not move the page**: fixed `height` + `overflow-y`,
  not `max-height`.
- **Inline `onclick` resolves against `window`**, so a class method needs a
  global wrapper (`function setView(n){ window.raceTimer.setView(n) }`).
- **Every `#if` on a misspelt macro is silently false.** `SF_MULTIPOLIT` is not
  the flag; `SF_MULTIPILOT` is (from `config.h`). Copy macro names from
  `config.h`.
- **`snprintf` returns what it would have written**: never `len += snprintf(...)`
  without clamping. Use `api::Writer` for JSON, and a scratch buffer for `fmt`.
- **Flashing is per-chip**: S3 bootloader at `0x0`, C5 at `0x2000`; a board that
  enumerates but does not boot is usually a wrong offset, not a firmware fault.
  Read `chip-id` before every write — the S3 and C5 share USB VID:PID.
- **A flat board of RSSI 1 is an untuned node, not sleep.** `view()` returns 1
  for a seat with frequency 0; a single `SET_FREQ` proves it.
- **Reset reason `ESP_RST_USB` (11)** means the USB peripheral reset the chip
  (opening a serial port, esptool, DTR/RTS) — that is not a crash.

## Adding things

### A web control + its endpoint

1. Add the control to `data/index.html` (and its handler to `app.js`).
2. Add a row to `api::kActions[]` in `src/web/web_api.h` — `handler`, `action`,
   `method`, `path`, `seats_only`, `summary`.
3. Serve it: a branch in `api::dispatch()` for a POST, or a formatter in
   `web_json.h` for a read. Add a `Backend` method if it needs firmware state.
4. `pio test -e native`: `test_web_contract.cpp` fails if a handler in the page
   has no row, or the page calls an `/api/` path that is not registered (both
   directions). Add cases to `test_web_api.cpp` for validation and the body.
5. Document it in `docs/WEB_API.md` (control map + endpoint reference).

### A test

Put it in `test/test_native/test_<unit>.cpp`, declare it and `RUN_TEST` it in
`test/test_native/main.cpp`. Prefer extracting the decision into a header-only
unit (like `lap_timer.h`, `receiver_policy.h`, `settings_rules.h`) over mocking
FreeRTOS/ESP-IDF. Check the case count printed by the run when you add one.

## Release

- Version lives in **two** places: `SF_FW_VERSION` in `src/config/config.h` and
  the "version x.y.z" line in `README.md`. Bump both in the same commit (minor
  for a capability, patch for a fix); tag with `git tag -a v<x.y.z>`.
- Publishing a GitHub release triggers `build.yml` (one zip per board +
  `ota.json`) and `build-flasher.yml` (desktop flash tool). Green CI proves
  nothing about the assets — check the asset list and `strings` a shipped
  `firmware.bin` for the new version.
- `main` → v4.0.0 is the C5-only line. `release/3.2` is the frozen RX5808 line
  (cut at v3.2.0); RX5808 fixes go there, tags `v3.2.<n>`, never merged back.
  Full process: `docs/RELEASING.md`.
- CI: `native-tests.yml` and `multi-board-tests.yml` run on push to `main`,
  `develop` and `release/*`; `build-validation.yml` is pull-request only;
  `build.yml` / `build-flasher.yml` run on `release: published`.

## Don't

- Don't "generalise" `TimingCore` into a multi-seat engine.
- Don't add RX5808-path features to `main` after 3.2.0.
- Don't hardcode band/channel tables or a second copy of the band names.
- Don't send JSON built by `snprintf` accumulation — use `api::Writer`.
- Don't claim on-hardware behaviour you have not seen on the bench; the host
  suite covers logic, not RF.
