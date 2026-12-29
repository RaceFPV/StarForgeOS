# Test audit — what is covered, what cannot be, and what was fixed

Three automated layers (details in `docs/TESTING.md`): `pio test -e native`
(114 host cases, under a second, no hardware), the LCD simulator's scripted
checks in `tools/lcd_sim/`, and `tools/build_all_envs.sh` over every firmware
environment.

## Coverage today

### Host-tested units

| Unit | Test | Covers |
|---|---|---|
| `src/config/bands.h` | `test_bands.cpp` | band tables, nearest match, Raceband stepping, one-char names |
| `src/config/settings_rules.h` | `test_settings_rules.cpp` | stored-threshold resolution (v2 pair, v1 `threshold` migration), single-number derivation (`thresholdsFromEnter` == calibration's pair), defaults |
| `src/config/config.h` | `test_board_pins_*.cpp` (one per board env) | the C5 link pins exist, are in range, distinct, and clear of every board pin |
| `src/session/lap_timer.h` | `test_lap_timer.cpp` | lap acceptance, minimum lap, best/last, history ring |
| `src/link/frame.h` | `test_frame.cpp`, `test_sflink_messages.cpp` | CRC-16, framing, decoder resync, payload layouts (big/little-endian fields) |
| `src/link/c5mk_proto.h` | `test_c5mk_proto.cpp` | C5MK encode/decode, smoothers, pass detector |
| `src/link/seat_health.h` | `test_seat_health.cpp` | untuned-sentinel rule |
| `src/web/calibration.h` | `test_calibration.cpp` | floor -> ENTER/EXIT, saturation, hysteresis, gap == `kExitGap` |
| `src/web/json_writer.h` | `test_json_writer.cpp` | bounded append, escaping, rollback, truncation refusal |
| `src/web/web_api.h` | `test_web_api.cpp` | every control action: validation, status codes, bodies, registry consistency, post-action coverage |
| `src/web/web_json.h` | `test_web_json.cpp` | status/laps/seat_laps/channels/RSSI shapes and buffer limits |
| `src/web/race_export.h` | `test_race_export.cpp` | JSON + CSV export shape and sizing |
| `src/hardware/battery_math.h` | `test_battery_math.cpp` | ADC -> tenths of a volt, offset, percentage clamping |
| `src/settings/wifi_ap.h` | `test_wifi_ap.cpp` | AP SSID (`SFOS-XXXX`) and password rules |
| `data/index.html`, `data/app.js` | `test_web_contract.cpp` | every inline handler and `/api/` URL against the registry, both ways; the boot "How many pilots?" prompt having the 1–8 buttons, the "don't ask again" box and the `pilots_pending` / `ask=0` wiring |

114 host test cases.

### LCD simulator checks (`tools/lcd_sim/`)

The real `src/ui/lcd_ui.cpp` + LVGL built for the host and driven by scripts:

- `scripts/selfcheck.txt` — 21 checks (expect page / text / notext / px /
  countdown / finish, `waitfor`, `diff` against a fresh shot);
- `scripts/goldens.txt` — frame-hash goldens for timer, grid, config, pilot and
  the welcome screen (`tools/lcd_sim/goldens/screens.txt`);
- `scripts/expect_fail.txt` — a deliberately failing script; its exit code must
  be 1 (so a green `selfcheck` cannot be a no-op);
- 10 screenshot scripts (`basic`, `swipe_tune`, `ask_toggle`, `race_grid`,
  `single_pilot`, `thr`, `countdown`, `readme_timer`, `readme_grid`,
  `readme_config`) — must run with no unknown command or crash.

### Not host-testable (and why)

| Code | Why | What is covered instead |
|---|---|---|
| `src/ui/lcd_ui.cpp` | LVGL widget tree on a panel | rendered and steered by `tools/lcd_sim` (checks + goldens); touch feel, panel and backlight need the bench |
| `src/link/sf_link.cpp` | UART driver + lock-held state machine | byte layouts in `frame.h` / `c5mk_proto.h` (tested); the state machine runs against the real node code in `test/compat/` |
| `src/session/session.cpp` | FreeRTOS spinlock, SfLink | whole races in `test/compat/`; lap timing in `lap_timer.h`; threshold/seat rules in `settings_rules.h` / `calibration.h`; the API paths are exercised through `test_web_api.cpp` with a fake backend |
| `src/web/web_server.cpp` | ESP-IDF httpd | validation/formatting moved to `web_api.h` / `web_json.h` (tested); handlers are thin; the page ↔ registry contract is tested |
| `src/platform/*.cpp` | ESP-IDF wrappers (hal, NVS, SPIFFS, httpd) | query parsing lives in `api::Params` / `json_writer.h` (tested) |
| `src/settings/settings.cpp`, `wifi_manager.cpp` | NVS / Wi-Fi stack | threshold resolution in `settings_rules.h`; AP SSID rules in `wifi_ap.h` (tested) |
| `src/hardware/{battery_monitor,CST820,lcd_panel}.cpp` | GPIO/ADC/PWM/SPI/I2C | battery arithmetic in `battery_math.h`; pin maps by the board pin checks |
| `src/standalone_mode.cpp`, `src/main.cpp` | orchestration | — |

## What still needs a bench

- Thresholds and AGC on real RF (never tuned from bench distances: racers fly
  1-2 ft away, not 2 in); the C5VTX rig is the tool for passes and timing.
- Touch feel and panel behaviour (swipe comfort, touch calibration, backlight).

## History: defects the 3.x audit pass caught

Kept for context — these were found against the 3.x line and fixed there.

1. **409 / 405 / 503 were sent as "500 Internal Server Error".**
   `HttpRequest::status_text()` only knew 200/400/404/500/501, so
   `set_seat_frequency` with no link (`409 link_not_c5`) and `select_seat` with
   no session (`503 no_session`) went out with a 500 status line. `405` did not
   exist at all.
2. **The Best Lap and Last Lap stat cards were never written.**
   `app.js` only updated them from `addLap()`/`updateLastLap()`, which belong to
   the WebSocket path and are never called: the page polls `/api/laps`. Both
   cards read `--:--` for a whole race. Now written in `updateLapDisplay()`.
3. **Two of the six bands were unreachable from the web.**
   `index.html` hard-coded four band names while `config/bands.h` (documented as
   the only copy) has the full table. The band list is now built from
   `GET /api/get_channels`, which is in turn built from `sf::kBandTable` — no
   second copy of the numbers.
4. **A race started from the web left the LCD behind.**
   Start/stop/clear only touched the `StandaloneMode` fields; the LCD was updated
   by the touch callbacks only. The server now reports `WebRaceEvent` to
   `StandaloneMode`, which updates the LCD.
5. **The legacy `threshold=` form did not reach the seats.**
   Only the `enter_rssi`/`exit_rssi` branch called `Session::setThresholds()`.
   Both now share one path, and the response carries `"pushed"` so a failed push
   is visible. (Since 4.0.0-alpha.5 `threshold=` is the one-number setting:
   ENTER = threshold, EXIT = threshold − 6.)
6. **`/api/rssi_history` budgeted 20 bytes a sample that are really 25.**
   It claimed more samples than it sent. The cap is now derived from the buffer
   (`api::maxRssiHistorySamples`), and a body that does not fit is a 500.
7. **`/api/status` silently dropped seats when the buffer got tight.**
   The response is now built through the bounded writer: it fits (tested with
   maximum field values) or the request fails with 500.
8. **`handleSeatLaps` accumulated `len` from nested `snprintf` without checks.**
   Replaced with the bounded writer; tested at 8 seats x 20 laps.
9. **Dead WebSocket-era code in `app.js`** (`handleMessage`, `addLap`,
   `updateRaceState`, `sendCommand`, `requestInitialData`, `updateFrequency`)
   plus the client-side race recorder and export builders. The page has polled
   HTTP only for a long time; the export is now server-side
   (`GET /api/race_export`).
10. **`docs/TESTING.md` said "Ten environments"** while
    `tools/build_all_envs.sh` builds every env in `platformio.ini`. The doc and
    the script are kept in step now (7 firmware envs in 4.x).

## Residual risks

- `src/web/web_server.cpp` shares one static response buffer
  (`WEB_BUFFER_SIZE`, 4 KB, streamed when a body is longer) across handlers; it relies on ESP-IDF's
  httpd running handlers serially (it does by default).
- The on-device (RF) behaviour is only as good as the C5VTX rig runs — the
  automated layers prove logic and layout, not the radio.
