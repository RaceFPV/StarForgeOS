# Test audit — what is covered, what cannot be, and what was fixed

Run `pio test -e native` (under a second, no hardware). Everything in the
"host" column below is in that run; the on-device suites need the matching
board attached.

## Coverage after this pass

### Host-tested units (pure logic, no board)

| Unit | Test | Covers |
|---|---|---|
| `src/config/bands.h` | `test_bands.cpp` | band tables, nearest match, Raceband stepping, one-char names |
| `src/config/settings_rules.h` | `test_settings_rules.cpp` | stored-threshold resolution: v2 pair, v1 `threshold` migration, defaults |
| `src/session/lap_timer.h` | `test_lap_timer.cpp` | lap acceptance, minimum lap, best/last, history ring |
| `src/link/frame.h` | `test_frame.cpp`, `test_sflink_messages.cpp` | CRC-16, framing, decoder resync, payload layouts (big/little-endian fields) |
| `src/link/c5mk_proto.h` | `test_c5mk_proto.cpp` | C5MK encode/decode, smoothers, pass detector |
| `src/link/seat_health.h` | `test_seat_health.cpp` | untuned-sentinel rule |
| `src/link/receiver_policy.h` | `test_receiver_policy.cpp` | boot source, probe window, late promotion, no re-decision |
| `src/web/calibration.h` | `test_calibration.cpp` | floor -> ENTER/EXIT, saturation, hysteresis |
| `src/web/json_writer.h` | `test_json_writer.cpp` | bounded append, escaping, rollback, truncation refusal |
| `src/web/web_api.h` | `test_web_api.cpp` | every control action: validation, status codes, bodies, registry consistency |
| `src/web/web_json.h` | `test_web_json.cpp` | status/laps/seat_laps/channels/RSSI shapes and buffer limits |
| `src/web/race_export.h` | `test_race_export.cpp` | JSON + CSV export shape and sizing |
| `src/filters/kalman.h` | `test_kalman.cpp` | first sample, gain, step response, spike damping |
| `src/hardware/battery_math.h` | `test_battery_math.cpp` | ADC -> tenths of a volt, offset, percentage clamping |
| `data/index.html`, `data/app.js` | `test_web_contract.cpp` | every inline handler and `/api/` URL against the registry, both ways |

104 host test cases.

### On-device suites (unchanged)

| Suite | Needs | Covers |
|---|---|---|
| `test_timing` | a board | TimingCore state, thresholds, frequency, lap buffer |
| `test_lcd` | LCD board | LCD/touch pins, I2C scan, backlight PWM, battery ADC |
| `test_wifi` | a board | AP bring-up, SSID from MAC, mDNS, web port |
| `test_hardware` | a board | pin configuration |

### Not host-testable (and why)

| Code | Why | What was done instead |
|---|---|---|
| `src/timing_core.cpp` | ADC/DMA/SPI/RX5808, FreeRTOS task | stays on-device (`test_timing`) |
| `src/ui/lcd_ui.cpp` | LVGL widget tree on a panel | stays on-device (`test_lcd`) |
| `src/link/sf_link.cpp` | UART driver + lock-held state machine | byte layouts moved to `frame.h` and tested; the rest needs a UART |
| `src/session/session.cpp` | FreeRTOS spinlock, SfLink, TimingCore | lap timing extracted to `lap_timer.h` (tested); rest is wiring |
| `src/web/web_server.cpp` | ESP-IDF httpd | validation/formatting moved to `web_api.h` / `web_json.h` (tested); handlers are thin |
| `src/platform/*.cpp` | ESP-IDF wrappers (hal, NVS, SPIFFS, httpd) | `http_request.h` lost its parsing, which now lives in `api::Params` (tested) |
| `src/settings/settings_manager.cpp`, `wifi_manager.cpp`, `config_loader.cpp` | NVS / Wi-Fi stack | the threshold-resolution rule moved to `settings_rules.h` (tested) |
| `src/hardware/{audio_output,status_led,battery_monitor,CST820,lcd_panel,board_displays}.cpp` | GPIO/ADC/DAC/PWM | battery arithmetic moved to `battery_math.h` (tested) |
| `src/standalone_mode.cpp`, `src/main.cpp` | orchestration | — |

## What the audit found

Ordered by what a user would notice. Each was fixed in this pass.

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
   `index.html` hard-coded `Raceband / Fatshark / Boscam_A / Boscam_E` while
   `config/bands.h` (documented as the only copy) has A/B/E/F/R/L. The band
   list is now built from `GET /api/get_channels`, which is in turn built from
   `sf::kBandTable` — no second copy of the numbers.
4. **A race started from the web left the LCD behind.**
   `handleStartRace`/`handleStopRace`/`handleClearLaps` only touched the
   `StandaloneMode` fields; the LCD was updated by the *touch* callbacks only,
   so the panel kept its "Ready" screen and stale lap counter. The server now
   reports `WebRaceEvent` to `StandaloneMode`, which updates the LCD.
5. **The legacy `threshold=` form did not reach the C5 seats.**
   Only the `enter_rssi`/`exit_rssi` branch called `Session::setThresholds()`;
   the `threshold=` branch tuned the (idle) RX5808 only. Both now share one
   path, and the response carries `"pushed"` so a failed push is visible.
6. **`/api/rssi_history` budgeted 20 bytes a sample that are really 25.**
   It claimed up to 1 633 samples in the 32 KB buffer and then broke out of the
   loop early, sending `"count"` for more samples than were in the array. The
   cap is now derived from the buffer (`api::maxRssiHistorySamples`), and a
   body that does not fit is a 500 instead of a short array.
7. **`/api/status` silently dropped seats when the buffer got tight.**
   The seat loop stopped at 96 bytes of headroom and still closed the array, so
   a full eight-seat board could report fewer seats without any error. The
   response is now built through the bounded writer: it fits (tested with
   maximum field values) or the request fails with 500.
8. **`handleSeatLaps` accumulated `len` from nested `snprintf` without checks**
   (the pattern that walks past the buffer once the payload grows). Replaced
   with the bounded writer; tested at 8 seats x 20 laps.
9. **Dead WebSocket-era code in `app.js`** (`handleMessage`, `addLap`,
   `updateRaceState`, `sendCommand`, `requestInitialData`, `updateFrequency`)
   plus the client-side race recorder and export builders. The page has polled
   HTTP only for a long time; the dead paths are what let (2) hide. The export
   is now server-side (`GET /api/race_export`) and the client recorder is gone.
10. **`docs/TESTING.md` said "Ten environments"** while `tools/build_all_envs.sh`
    builds twenty, and its unit table listed 2 of the 5 units that existed. Both
    updated.
11. **`esp32-s2` overflowed `dram0_0_seg` by 4 328 bytes.** The single response
    buffer that replaced ~57 KB of per-handler statics is an *increase* on
    boards where `RSSI_HISTORY_ENABLED` is 0 (esp32-s2 falls into the generic
    branch): those never had the 32 KB RSSI buffer to begin with.
    `JSON_RESPONSE_BUFFER_SIZE` is now 8 KB for them and the RSSI row array is
    behind the same `#if`. After the change the S2 build uses 48 676 bytes of
    static DRAM, 13 KB less than before this pass.

## API additions in this pass

Every web control now has a 1:1 endpoint (see `docs/WEB_API.md`):

- `POST /api/audio` and `POST /api/audio/test` — Audio On/Off and Test Audio.
  Persisted in NVS (`sfos/audio_en`); `StandaloneMode` mutes its own lap
  announcement when off.
- `POST /api/view` — the Pilots/Timer toggle, persisted (`sfos/web_view`) and
  reported in `/api/status`.
- `GET /api/race_export` — Download Race Data (JSON or CSV).
- `GET /api/get_channels?band=R` — the band select, one band at a time.
- `/api/status` gained `audio_enabled`, `view`, `firmware`; `set_threshold`
  gained `pushed`; `set_threshold` with `threshold=` echoes all three values.

## Residual risks (not addressed)

- `handleGetConfig` still accumulates into its buffer with unchecked `snprintf`
  calls (bounded today: at most eight keys into 2 KB).
- `src/web/web_server.cpp` shares one 32 KB response buffer across handlers; it
  relies on ESP-IDF's httpd running handlers serially (it does by default), as
  the previous per-handler statics did.
- The on-device suites have not been re-run as part of this pass: they need
  the board and, for `test_lcd`, the panel.
