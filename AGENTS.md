# AGENTS.md

Guidance for AI coding agents working in this repository. It is a map of the
rules that are expensive to rediscover; the detail lives in `docs/`.

## What this is

StarForgeOS is the lap-timer **host** firmware (ESP-IDF, Wi-Fi AP, web UI; LVGL +
touch on the two boards that have an LCD: Waveshare ESP32-S3-Touch-LCD-2 and
JC2432W328C). It times laps
from an RF receiver and serves a dashboard at `http://192.168.4.1` / `sfos.local`.

**4.x is C5-only.** The only receiver is an ESP32-C5 daughterboard (firmware in
the separate `starforge-legacy` repo) on UART1 at 921600 baud, giving up to 8
seats with per-seat RSSI and pass events. The RX5808/SPI path was removed at
4.0.0; v3.2.0 on the `release/3.2` branch is the last build for an RX5808. Do
not add back a second receiver path.

## Commands

| Task | Command |
|---|---|
| Host tests (required before any commit) | `pio test -e native` — under a second, no hardware |
| Compatibility with the daughterboard firmware (run after touching `src/link` or `src/session`) | `test/compat/run.sh [path/to/starforge-legacy]` — a few seconds, no hardware |
| Web server, page and thread safety (run after touching `src/web`, `src/session`, `src/settings` or `data/`) | `test/web/run.sh [path/to/starforge-legacy]` — under a minute, no hardware |
| Build the firmware | `pio run -e esp32-s3-touch` |
| Build the web filesystem image | `pio run -e esp32-s3-touch -t buildfs` |
| Run the flash from the CLI | `esptool -p <port> -b 921600 write-flash 0x0 bootloader.bin 0x8000 partitions.bin 0x10000 firmware.bin 0x290000 spiffs.bin` |
| LCD simulator (host build of the touch UI) | `tools/lcd_sim/build.sh` then `tools/lcd_sim/build/lcdsim tools/lcd_sim/scripts/selfcheck.txt` (exit code 1 on a failed check); `scripts/goldens.txt` for the 5 golden screens — see `tools/lcd_sim/README.md` |
| Build every firmware env | `tools/build_all_envs.sh` |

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
| `src/session/session.*`, `lap_timer.h` | **the** state model: seats, pilot count (1-8, `settings::pilotCount()`), race arm, thresholds, laps, RSSI trace |
| `src/link/sf_link.*`, `frame.h`, `c5mk_proto.h`, `seat_health.h` | C5 link: framing, two wire protocols (sflink / C5MK), seat health |
| `src/ui/lcd_ui.*` | LVGL touch UI: timer (boot page), grid, config (global settings), pilot screen, boot "How many pilots?" welcome; swipe chain **timer → grid → config** going left, back to the right with no wrap; a header strip (`addHeader`) on every screen — see `docs/LCD_UI.md` |
| `tools/lcd_sim/` | host build of the real `lcd_ui.cpp` + LVGL: scripted taps/swipes, screenshots, `expect`/`waitfor` checks, golden frame hashes, pixel `diff` |
| `src/web/web_server.*`, `web_api.h`, `web_json.h`, `race_export.h`, `json_writer.h`, `calibration.h` | HTTP server; the control API and its registry; response formatters |
| `src/config/config.h` | everything a board or a build can change: pins, features, Wi-Fi AP, web server; product limits (seats, frequency range, countdowns) are in `limits.h` |
| `src/settings/settings.*` | everything the board remembers across a reboot (NVS namespace `sfos`), one getter/setter pair each |
| `src/config/bands.h` | the only band/channel table (A B E F R L + the HD row) |
| `src/hardware/`, `src/platform/` | board peripherals; HAL/NVS/SPIFFS/httpd wrappers |
| `data/` | the web page (SPIFFS) — `index.html`, `app.js`, `style.css` |
| `test/test_native/` | host tests (Unity) |
| `test/web/` | the real web server on a PC socket: endpoints, thread sanitizer, the page in jsdom |
| `test/compat/` | races the real `SfLink` + `Session` against the real starforge-legacy node code, on the host |
| `docs/` | `QUICKSTART.md`, `WEB_API.md`, `LCD_UI.md`, `TESTING.md`, `TEST_AUDIT.md`, `RELEASING.md`, `DAUGHTERBOARD_PROTOCOL.md`, `C5_DAUGHTERBOARD.md`, `boards/`, `decisions/0001-session-layer.md` |

## The C5 link and on-host flashing

- Every board defines `C5_LINK_TX_PIN`, `C5_LINK_RX_PIN`, `C5_RESET_PIN` (C5 EN)
  and `C5_BOOT_PIN` (C5 IO9) in `config.h`; the pin table is in
  `docs/C5_DAUGHTERBOARD.md`. `C5_RESET_PIN` low resets the C5, `C5_BOOT_PIN`
  low at reset puts it in the ROM serial bootloader — that is how the host can
  flash the daughterboard over the link UART without a C5 USB port.
- The seven firmware envs are esp32-s3-touch, jc2432w328c (CYD), esp32-s3-t-energy,
  esp32-s3 (devkit), esp32dev, esp32-c6 and esp32-c3 - all C5-only (no SPI path,
  no `SF_MULTIPILOT` guards). Dropped at 4.0: esp32-s2, esp32dev-2mb, and the C3
  variants that only existed for a status LED / OLED (nuclearcounter, c3-zero,
  c3-supermini).

## Architecture rules

- **`Session` is the only state model.** Web, LCD and export read it; nothing
  else counts laps. It owns the per-seat snapshots, the race arm state, the
  pass thresholds (stored host-side, pushed to the node on every connect) and
  the RSSI trace of the selected pilot.
- **The receiver is the C5 link and nothing else.** `SfLink` is the one
  receiver; there is no router, no probe, no preference NVS key. A link that
  stops answering is reported lost (`/api/status receiver_lost`), never silently
  replaced.
- **The band table is `src/config/bands.h` and nothing else.** Link defaults,
  LCD, web (`/api/get_channels`) all index it.
- **The web page is a client of the control API.** Every control has an entry in
  `api::kActions[]` (`src/web/web_api.h`); `WebServerManager` is the
  `api::Backend` and registers its POST routes from the same table. Responses
  are built by `web_json.h` / `race_export.h` formatters over a bounded
  `api::Writer` — an append that does not fit fails the request (500), it never
  truncates. `HttpRequest::stream()` runs a formatter through one shared 4 KB
  buffer, so a long response (the export) needs no buffer of its own size.
- **`SfLink` holds `mu_` for its whole `handleFrame` switch** — never call
  `send()` or `log_fmt` from inside it; both can block with the lock held and
  wedge every reader (symptom: task-watchdog backtrace in `Session::update` and
  `daughterboard lost (3001 ms)`). `Session` reads the link through **one**
  `snapshot()` at ~20 Hz, never field by field.
- **Seats, lap timers and the RSSI ring are shared by three tasks** (main loop,
  HTTP, LCD). Every access in `session.cpp` holds a `Guard`; nothing that can
  block (the link, the log, NVS) runs under it. A change to a saved setting also
  holds `change_mu_`, so state, NVS and daughterboard get the same value.
- **LVGL is not thread-safe.** `LcdUI::uiTask` holds `LcdUI::mutex()` for each
  tick; anything else that touches the UI takes it first. UI callbacks already
  run with it held.
- **The tick is 100 Hz.** `vTaskDelay(pdMS_TO_TICKS(5))` is `vTaskDelay(0)` and
  does not sleep. Use `hal_delay_ms()`, which rounds up.
- **Generated `sdkconfig.<env>` files win over `sdkconfig.defaults`.** Delete them
  after changing a default, or the change silently does nothing.

## Rules that came out of real failures

- **`ESP_LOGI`/`ESP_LOGW` compile to nothing on this board** (max log level is
  below INFO). Use `log_fmt()` / `log_line()` from `platform/hal.h`. A missing
  log line is never evidence on its own — the format string may just have been
  stripped.
- **LCD labels must be ASCII.** The bundled Montserrat fonts are ASCII-only, so
  a middle dot renders as a missing-glyph box. `grep -cP "[^\x00-\x7F]"
  src/ui/lcd_ui.cpp` must be 0.
- **Build tiles with `createElement`/`textContent`** — never `innerHTML +=` in an
  update path (it leaks nodes and drops scroll position). Keep it
  that way.
- **Bump `?v=` in `data/index.html` whenever `app.js` or `style.css` change** —
  and bump both together (`test_web_contract.cpp` asserts they match). The
  stylesheet and script are served `immutable` and `index.html` for 5 minutes,
  so a cached script outlives a flash unless the `?v=` moves.
- **A list that grows must not move the page**: fixed `height` + `overflow-y`,
  not `max-height`.
- **Inline `onclick` resolves against `window`**, so a class method needs a
  global wrapper (the "window handlers" section of `app.js`).
- **Every `#if` on a misspelt macro is silently false.** Copy macro names from
  `config.h` rather than typing them.
- **`snprintf` returns what it would have written**: never `len += snprintf(...)`
  without clamping. Use `api::Writer` for JSON, and a scratch buffer for `fmt`.
- **Flashing is per-chip**: S3 bootloader at `0x0`, C5 at `0x2000`; a board that
  enumerates but does not boot is usually a wrong offset, not a firmware fault.
  Read `chip-id` before every write — the S3 and C5 share USB VID:PID.
- **A flat board of RSSI 1 is an untuned node, not sleep.** `view()` returns 1
  for a seat with frequency 0; a single `SET_FREQ` proves it.
- **A seat the host is not using is sent frequency 0, never left as it was.**
  The node's `SET_SEATS` with count N only programs seats 0..N-1; its sampler
  only skips a seat whose frequency is 0. `SfLink::pushSeatTable()` sends the
  whole board with the tail 0 first and then the count-N frame, so the unused
  seats stop being hopped *and* the node's `activeSeats_` (HELLO_ACK,
  `c5.seats_active`) matches the set pilot count. A retune rewrites the mask too
  on the C5MK path; do not fall back to an 8-seat scan list there.
- **Reset reason `ESP_RST_USB` (11)** means the USB peripheral reset the chip
  (opening a serial port, esptool, DTR/RTS) — that is not a crash.

## Adding things

### A web control + its endpoint

1. Add the control to `data/index.html` (and its handler to `app.js`).
2. Add a row to `api::kActions[]` in `src/web/web_api.h` — `handler`, `action`,
   `method`, `path`, `summary`.
3. Serve it: a handler in `detail::kHandlers[]` for a POST, or a formatter in
   `web_json.h` for a read. Add a `Backend` method if it needs firmware state.
4. `pio test -e native`: `test_web_contract.cpp` fails if a handler in the page
   has no row, or the page calls an `/api/` path that is not registered (both
   directions). Add cases to `test_web_api.cpp` for validation and the body.
5. Document it in `docs/WEB_API.md` (control map + endpoint reference).

### A touchscreen control (LCD)

Every control on the panel must reach the same state the web API writes, or the
two views disagree. The pattern:

1. Widget + handler in `src/ui/lcd_ui.cpp`; store the last fed value so the
   100 ms pass repaints only on change.
2. A `set*Callback()` on `LcdUI` (`src/ui/lcd_ui.h`) and a lambda in
   `StandaloneMode` (`src/standalone_mode.cpp`) that writes `Session` /
   `settings::` — never a private LcdUI-only copy of the state.
3. Expose it: `Session`/`settings::` → `/api/status` (or a POST endpoint) so the
   web page shows it, plus the reverse feed in the 100 ms pass
   (`updateThreshold`, `updateAskPilots`, `updateCountdownSeconds`, …).
4. Drive it in `tools/lcd_sim/`: add script lines to `scripts/selfcheck.txt`
   (or a new script with `expect`), and re-baseline `scripts/goldens.txt`
   (the five screen hashes exist to notice unintended layout drift).
5. Update `docs/LCD_UI.md` (and `docs/WEB_API.md` if an endpoint changed).

### A test

Put it in `test/test_native/test_<unit>.cpp`, declare it and `RUN_TEST` it in
`test/test_native/main.cpp`. Prefer extracting the decision into a header-only
unit (like `lap_timer.h`, `seat_health.h`, `settings_rules.h`) over mocking
FreeRTOS/ESP-IDF. Check the case count printed by the run when you add one.

## Release

- Version lives in **two** places: `SF_FW_VERSION` in `src/config/config.h` and
  the "version x.y.z" line in `README.md`. Bump both in the same commit;
  `4.0.0-alpha.N` style pre-releases are tagged `v4.0.0-alpha.N`. Two flash-site
  doc examples also quote the current tag and move with them:
  `flash_web/make_manifest.py` (the semver docstring) and `flash_web/README.md`
  (the deploy example) — `grep -rn "alpha\."` (minus `.pio`) finds all four.
  **Re-record the LCD goldens in the same commit** — the header strip draws the
  version on every screen: `LCDSIM_UPDATE_GOLDENS=1 tools/lcd_sim/build/lcdsim
  tools/lcd_sim/scripts/goldens.txt`, then run `scripts/selfcheck.txt` (it
  asserts `4.0.0-alpha`, which survives a bump).
- Publishing a GitHub release triggers `build.yml`: it builds all seven
  `StarForge-<env>.zip` assets and, once they are attached, its
  `notify-flash-site` job dispatches the flash-site deploy in `starforge-ota`
  (secret `FLASH_SITE_DISPATCH_TOKEN`; no AWS credentials live in this repo).
  `promo-site.yml` publishes the static promo page in `promo/` to GitHub Pages.
  The browser flasher itself is published to https://starforge.racefpv.io/
  (CloudFront + S3) by that workflow; by hand it is
  `infra/scripts/deploy-flash-site.sh [tag ...]` from a starforge-ota checkout
  or `gh workflow run deploy-flash-site.yml -R RaceFPV/starforge-ota`. A tag
  is not done until the flasher serves it (check `versions.json`). Check the
  asset list and `strings` a shipped `firmware.bin` for the new version.
- The flasher is `flash_web/` (esp-web-tools over WebSerial, static, no
  Electron), one page with a Device picker: StarForgeOS host for all seven
  boards (`manifests/<env>/<tag>.json`, `firmware/<env>/<tag>/`, shared
  `versions.json`; per-board chip family and offsets) and starforge-legacy for
  the C5 daughterboard (ESP32-C5, `legacy/manifests/`, `legacy/firmware/`).
  `make_manifest.py [--board ENV] [--legacy]` builds them;
  `deploy-flash-site.sh` publishes every host env zip + legacy (`--host` /
  `--legacy` tags). *Detect board* reads the boot banner ("Board: ...") or
  ROM banner over USB to preselect. It is served from S3 behind CloudFront by
  starforge-ota's `infra/modules/flash-site`, which also runs the anonymous
  flash-statistics collector (`POST /e`, `GET /stats`) with WAF rate limits in
  front. Pages (promo page only) must be set to "GitHub Actions" as its source.
- `main` → 4.x is the C5-only line. `release/3.2` is the frozen RX5808 line
  (cut at v3.2.0); RX5808 fixes go there, tags `v3.2.<n>`, never merged back.
  Full process: `docs/RELEASING.md`.
- CI: `ci-build.yml` builds all seven host envs on push to `main`, `develop` and
  `release/*`; `native-tests.yml` runs the host suite on the same events;
  `build.yml` runs on `release: published`.

## Don't

- Don't add a second receiver path or a second lap counter.
- Don't make EXIT a setting. The threshold is one number (ENTER); EXIT is
  derived `sf::kExitGap` (6) below it — in `settings_rules.h` — and the LCD, the
  web page and `POST /api/set_threshold` all go through that derivation.
- Don't hand-build a screen's title/battery row: call `addHeader(scr)` last on
  each screen (before `attachPageSwipe`) so it is pinned and on top.
- Don't hardcode band/channel tables or a second copy of the band names.
- Don't send JSON built by `snprintf` accumulation — use `api::Writer`.
- Don't claim on-hardware behaviour you have not seen on the bench; the host
  suite covers logic, not RF.
