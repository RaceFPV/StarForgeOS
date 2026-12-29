# StarForgeOS web control API

The page in `data/index.html` is a client of this API: every button, select and
slider either calls one of these endpoints or is declared client-only in the
registry. The registry lives in `src/web/web_api.h` (`kActions[]`) and the
firmware builds its route table from it, so a control and its endpoint cannot
drift apart without a host test failing (`pio test -e native`).

Base URL: `http://192.168.4.1` (or `http://sfos.local`). All request bodies are
`application/x-www-form-urlencoded`; every response is JSON unless noted.

## Control map

One row per clickable option in the web UI.

| Control | Page handler | Action | Method | Path |
|---|---|---|---|---|
| Start Race | `startRace()` | `start_race` | POST | `/api/start_race` |
| Stop Race | `stopRace()` | `stop_race` | POST | `/api/stop_race` |
| Clear Laps | `clearLaps()` | `clear_laps` | POST | `/api/clear_laps` |
| Audio On/Off | `toggleAudio()` | `audio_set` | POST | `/api/audio` |
| Test Audio | `testAudio()` | `audio_test` | POST | `/api/audio/test` |
| Download Race Data | `downloadRaceData()` | `race_export` | GET | `/api/race_export` |
| FPV Band select | `updateChannels()` → `raceTimer.bandChanged()` | `channels`, then `set_frequency` / `set_seat_frequency` | GET, POST | `/api/get_channels` (channel list), then retunes keeping the channel number |
| Channel select | `setFrequency()` | `set_frequency` | POST | `/api/set_frequency` |
| Channel select, pilot selected | `setFrequency()` | `set_seat_frequency` | POST | `/api/set_seat_frequency` |
| Threshold slider | `updateThresholdServer()` | `set_threshold` | POST | `/api/set_threshold` |
| Per-pilot threshold Set | `applySeatThreshold(i)` | `set_threshold` | POST | `/api/set_threshold` (with `seat`) |
| Per-pilot threshold Use global | `clearSeatThreshold(i)` | `set_threshold` | POST | `/api/set_threshold` (with `seat` + `clear`) |
| Measure noise floor | `calibrateNow()` | `calibrate` | POST | `/api/calibrate` |
| Pilot tile | `raceTimer.selectSeat()` | `select_seat` | POST | `/api/select_seat` |
| Pilots / Timer toggle | `setView()` | `view_set` | POST | `/api/view` |
| Pilots select | `setPilots()` | `pilots_set` | POST | `/api/pilots` |
| Ask for pilots at boot (checkbox) | `setPilots()` | `pilots_set` | POST | `/api/pilots` |
| Boot "How many pilots?" prompt ("Don't ask again" box) | `setPilots(n)` | `pilots_set` | POST | `/api/pilots` |
| Start countdown select | `setCountdown()` | `countdown_set` | POST | `/api/countdown` |
| Configuration header | `toggleConfig()` | `client_only` | – | – |
| Threshold slider label | `updateThresholdVisual()` | `client_only` | – | – |

The page also polls `/api/status` (250 ms after the last answer, slower in the
background or while the board does not answer), fetches `/api/laps` when the
selected pilot or its lap count changes, `/api/seat_laps` when any count moves, and `/api/get_channels` at
load.

Client-only is not a gap: the Configuration accordion and the slider labels are
presentation state with no device meaning. They are listed so the contract test
can account for every handler in the page.

**One state, two views.** The touchscreen and the page drive the same device
state, and the page mirrors the board on every 250 ms `/api/status` poll: a
change made on the touchscreen — threshold ±, pilots count, ask at boot, start
countdown, a retune on the pilot screen, a per-pilot threshold, the selected
seat, start / stop / clear — shows up on the page without a reload (the
threshold slider, the band/channel selects for the selected pilot, the Pilots
select, the ask-at-boot checkbox, the boot "How many pilots?" prompt, the
countdown select, the per-pilot threshold rows and the seat tiles all follow
the status). Device-local only: the
touchscreen's brightness slider (panel brightness) — and web-only by nature:
the noise-floor calibration, the Pilots/Timer view toggle and the audio toggle
(browser speech; 4.x has no device audio).

## POST endpoints

### `POST /api/start_race`

Arms the race, clears lap data on the timing core and the session, and puts the
LCD in the racing state.

`200 {"status":"race_started"}`

### `POST /api/stop_race`

`200 {"status":"race_stopped"}`

### `POST /api/clear_laps`

`200 {"status":"laps_cleared"}`

### `POST /api/set_frequency`

| Field | Range | Notes |
|---|---|---|
| `frequency` | 5000–6000 MHz | what the C5 node accepts, so LowRace (5362+) works; the selected pilot's seat (session state, not in NVS) |

- `200 {"status":"frequency_set","frequency":5800}`
- `400 {"error":"missing_frequency"}`
- `400 {"error":"invalid_frequency"}`

### `POST /api/set_seat_frequency`

| Field | Range | Notes |
|---|---|---|
| `seat` | 0–7 | |
| `frequency` | 5000–6000 MHz | what the C5 node accepts, so LowRace (5362+) works |

- `200 {"status":"seat_frequency_set","seat":1,"frequency":5362}`
- `400 {"error":"missing_seat_or_frequency"}`
- `400 {"error":"invalid_seat"}` / `{"error":"invalid_frequency"}`
- `409 {"error":"link_not_c5"}` — valid request, no seat link is up

### `POST /api/set_threshold`

The threshold is **one number**: `threshold` is the level a pass must reach
(ENTER); EXIT is derived 6 below it (`sf::kExitGap`, the same gap calibration
produces — floor+10 vs floor+4). Without `seat` it sets the **global**
threshold (the fallback); with `seat` it sets that pilot's own override, which
wins over the global threshold until it is cleared. The raw pair is still
accepted for scripts and experiments; the UI never sends it.

| Field | Range | Notes |
|---|---|---|
| `threshold` | 7–255 | the setting as the user sees it: `enter = threshold`, `exit = threshold - 6`; `0`–`6` would leave no hysteresis and are refused |
| `enter_rssi`, `exit_rssi` | 0–255, `enter > exit` | raw pair, applied as given |
| `seat` | 0–7 | optional: act on that pilot's override instead of the global threshold |
| `clear` | `1`/`true`/`0`/`false` | with `seat`: drop the override, the pilot follows the global threshold again |

- `200 {"status":"threshold_set","threshold":130,"enter_rssi":130,"exit_rssi":124,"pushed":true}` — `threshold` is echoed for the one-number form; `pushed` is false when no daughterboard link was up to receive it
- `200 {"status":"threshold_set","enter_rssi":130,"exit_rssi":118,"pushed":true}` — raw-pair form (no `threshold` echo)
- `200 {"status":"seat_threshold_set","seat":1,"override":true,"threshold":140,"enter_rssi":140,"exit_rssi":134,"pushed":true}`
- `200 {"status":"seat_threshold_cleared","seat":1,"override":false,"pushed":true}`
- `400 {"error":"missing_threshold"}` / `{"error":"invalid_threshold"}`
- `400 {"error":"invalid_seat"}` / `{"error":"invalid_clear"}`
- `409 {"error":"seat_not_active"}` — `seat` is past the configured pilot count
  (`POST /api/pilots`)

### `POST /api/calibrate`

Samples the idle floor for ~2 s across all seats (blocking; nothing may be
transmitting), derives `ENTER = floor + 10`, `EXIT = floor + 4`, applies, saves
and pushes them.

- `200 {"status":"calibrated","floor_rssi":118,"enter_rssi":128,"exit_rssi":122}`
  with `"warning":"floor_high"` when the floor is ≥ 128 (a VTX was probably on)
- `409 {"error":"no_seats"}` — no pilots configured
- `500 {"error":"calibration_failed"}`

### `POST /api/select_seat`

| Field | Range | Notes |
|---|---|---|
| `seat` | 0–7, and `< seat_count` | the pilot the touchscreen settings act on |

- `200 {"selected_seat":3}`
- `400 {"error":"invalid_seat"}`
- `503 {"error":"no_session"}`

### `POST /api/audio`

| Field | Values | Notes |
|---|---|---|
| `enabled` | `1`/`0`/`true`/`false`/`on`/`off` | persisted (`sfos/audio_en`); the page's spoken lap calls (browser speech — 4.x boards have no speaker) |

- `200 {"status":"audio_set","enabled":false}`
- `400 {"error":"missing_enabled"}` / `{"error":"invalid_enabled"}`

The current value is reported as `audio_enabled` in `/api/status`.

### `POST /api/audio/test`

Plays the device tone where the board has an audio output.

`200 {"status":"audio_test","played":true}` — `played` is false on boards
without `ENABLE_AUDIO` (the page still speaks the sample time in the browser).

### `POST /api/view`

| Field | Values | Notes |
|---|---|---|
| `view` | `pilots` \| `timer` | persisted (`sfos/web_view`), reported as `view` in `/api/status` |

- `200 {"status":"view_set","view":"pilots"}`
- `400 {"error":"missing_view"}` / `{"error":"invalid_view"}`

### `POST /api/pilots`

How many pilots the board tracks, 1–8, and whether "How many pilots?" is asked
at boot. Both fields are optional, but at least one is required (the
Configuration row posts them together; the boot prompt's buttons post `pilots`,
plus `ask=0` when its "Don't ask again" box is ticked). `pilots` is persisted as
`sfos/pilots`: the number of tiles, `seat_count` and the seat table sent to the
daughterboard all follow it. Seats past the count are sent to the node as "off"
(frequency 0) so it stops hopping them, and their lap state is dropped. The
first write also sets `pilots_chosen`. `ask` is persisted as `sfos/pilots_ask`:
true (default) shows the "How many pilots?" question at every boot — the
touchscreen welcome and the web page's prompt; "don't ask again" on either
clears it, and the Configuration checkbox sets it back.

| Field | Values | Notes |
|---|---|---|
| `pilots` | 1–8 | number of pilots |
| `ask` | `1`/`0`/`true`/`false`/`on`/`off` | ask "How many pilots?" at boot |

- `200 {"status":"pilots_set","pilots":3,"ask":true}` — echoes what is in force
- `400 {"error":"missing_pilots"}` — neither field given
- `400 {"error":"invalid_pilots"}` / `{"error":"invalid_ask"}`
- `500 {"error":"pilots_not_saved"}` / `{"error":"pilots_ask_not_saved"}` — NVS refused the write

The touchscreen asks the same question at every boot ("How many pilots?" with
a "don't ask again" toggle), and the touchscreen's config page (swipe left:
timer → grid → config) carries the same stepper plus an **Ask at boot**
ON/OFF toggle for the same `ask` flag.

The web page asks it too: while `/api/status` reports `pilots_pending:true`
(the boot question has not been answered since boot) it shows the same
"How many pilots?" card — 1–8 with the stored count highlighted, plus a
**Don't ask again** checkbox. Tapping a number posts `pilots=N` (and `ask=0`
when the box is ticked), the same write the touchscreen welcome makes, so
answering on either UI clears `pilots_pending` and the other one's prompt goes
away on its next poll (the touchscreen welcome dismisses, the browser hides the
card). Nothing on the page waits on the prompt: polling and race state keep
running while it is up.

### `POST /api/countdown`

How long the "5, 4, … GO!" countdown runs before a race starts, on the
touchscreen and in the browser dialog. Persisted as `sfos/countdown`.

| Field | Values | Notes |
|---|---|---|
| `seconds` | `5`, `10`, `15` | the only three lengths; default 5 |

- `200 {"status":"countdown_set","seconds":10}` — echoes what is in force
- `400 {"error":"missing_seconds"}` — no `seconds` field
- `400 {"error":"invalid_countdown"}` — not 5, 10 or 15
- `500 {"error":"countdown_not_saved"}` — NVS refused the write

The touchscreen's config page has a **Countdown** box with `5 s` / `10 s` /
`15 s` buttons for the same setting; the web select and the LCD buttons mirror
each other on the next `/api/status` poll.

## GET endpoints

### `GET /api/status`

The scalars (`rssi`, `frequency`, `lap_count`, …) keep reporting seat 0 so
older consumers work; `seats` is the seat **count** and `seats_detail[]` the
per-seat array.

```json
{"status":"ready","lap_count":0,"uptime":12345,"rssi":118,"frequency":5800,
 "enter_rssi":128,"exit_rssi":122,"threshold":128,"crossing":false,
 "receiver":"c5","seats":8,"receiver_lost":false,
 "seat_count":8,"race_active":false,"selected_seat":0,
 "seats_detail":[{"s":0,"rssi":118,"laps":0,"peak":0,"mhz":5658,"last_lap_ms":0,"best_lap_ms":0,
                  "e":128,"x":122,"o":false}],
 "c5":{"connected":true,"fw":"2.3.4","seats_max":8,"seats_active":8,"link_pair":1,"frames_ok":900,"proto":"sflink"},
 "battery":{"voltage":4.05,"percentage":87,"charging":false},
 "audio_enabled":true,"view":"pilots","pilots_chosen":true,"pilots_ask":true,"pilots_pending":false,"countdown":5,
 "firmware":"4.0.0-alpha.5"}
```

Each `seats_detail[]` entry carries the thresholds that seat actually uses:
`e` (ENTER) and `x` (EXIT) are its own override when `o` is true (the override
is one number, EXIT derived 6 below), else the global `enter_rssi`/`exit_rssi`. `seat_count` (and `seats`) is the pilot count the board was set to
(`POST /api/pilots`); `pilots_chosen` is false until a count has been saved at
least once; `pilots_ask` is whether the boot "How many pilots?" question is
asked (the Configuration "ask at boot" box mirrors it); `pilots_pending` is
true from boot until that question is answered this boot on either UI — the
page shows its "How many pilots?" prompt while it is true (see
`POST /api/pilots`); `countdown` is the start countdown in seconds
(`POST /api/countdown`). `receiver`/`seats`/`receiver_lost` appear when a
receiver router exists; `c5` when a link is compiled in; `battery` once a
reading has been cached. `audio_enabled`, `view`, `pilots_chosen`,
`pilots_ask`, `pilots_pending`, `countdown` and `firmware` are always present.

### `GET /api/laps`

Array of up to `MAX_LAPS_STORED` (50) laps, oldest first; older ones drop
out and the rest keep their `lap_number`.

```json
[{"lap_number":1,"timestamp_ms":14500,"peak_rssi":210,"lap_time_ms":4500}]
```

The first crossing starts the clock; each lap is measured from the one before.
`timestamp_ms` is the race start plus the laps up to and including this one.

### `GET /api/seat_laps`

```json
{"seats":[{"s":0,"laps":[6100,6050]},{"s":1,"laps":[]}]}
```

Up to 20 laps per seat, oldest first. `{"seats":[]}` on single-seat builds.

### `GET /api/get_channels[?band=R]`

Built from the firmware band table (`src/config/bands.h`) — the only copy of
the frequencies. Band names are the ids the LCD uses: `A B E F R L`, plus `HD`.

```json
{"bands":{"A":[{"channel":"A1","frequency":5865}, …],"B":[…],"E":[…],"F":[…],"R":[…],"L":[…],"HD":[…]}}
```

With `?band=R` the answer carries only that band plus `"band":"R"`.

`HD` is the DJI / Walksnail Avatar channel plan (5660, 5695, 5735, 5770, 5805, 5878, 5914, 5839 - channel 8 is DJI's
public channel). HDZero uses Raceband exactly, so `R` is its band too.
Unknown band: `400 {"error":"invalid_band"}`.

### `GET /api/race_export[?format=json|csv]`

Laps plus the device's 50 Hz RSSI history. `format` defaults to JSON.
`csv` is `text/csv` with `Content-Disposition: attachment`.

JSON:

```json
{"metadata":{"exportVersion":"1.0","source":"StarForgeOS","firmware":"4.0.0-alpha.5",
  "clock":"uptime_ms","raceStartMs":10000,"enterThreshold":128,"exitThreshold":122,
  "frequency":5800,"racing":false,"seatCount":8,"selectedSeat":0,"lapCount":1,
  "rssiSampleCount":1000,"rssiSampleTotal":1000},
 "laps":[{"lapNumber":1,"timestamp":15000,"lapTime":5000,"peakRSSI":210}],
 "rssiHistory":[{"timestamp":0,"rssi":118}]}
```

Timestamps are the device's uptime clock in milliseconds (no RTC, no NTP),
which `"clock":"uptime_ms"` says out loud. The response is streamed, so it
carries the whole trace the device holds (`rssiSampleCount` = `rssiSampleTotal`);
once the ring has wrapped, the oldest sixteenth is left out because it is about to
be overwritten. A transfer that breaks off ends without the closing chunk.

`400 {"error":"invalid_format"}` for any other `format`.

### `GET /api/rssi_history`

`{"count":N,"samples":[{"t":0,"r":118}]}` — the same trace as the
export.
Diagnostic endpoint: the page no longer calls it (the export does).

### `GET /api/spiffs_info`

Diagnostics: the mounted filesystem's contents. Not referenced by the page and
not part of the control registry.

## Status codes and errors

| Code | Meaning |
|---|---|
| 200 | done |
| 400 | a parameter is missing, malformed or out of range |
| 404 | path not in the registry |
| 405 | path exists, wrong verb |
| 409 | valid request, the device cannot do it right now (`link_not_c5`, `no_seats`) |
| 500 | the device failed (`response_too_large`, `calibration_failed`, `view_not_saved`, `pilots_not_saved`, `countdown_not_saved`) |
| 413 | `body_too_large` (512 bytes or more) |
| 503 | `no_session` |

Every error body is `{"error":"<code>"}`. Numbers are parsed strictly: a
missing, empty, non-numeric or out-of-range value is a 400, never a silent 0.

## Testing

```bash
pio test -e native   # <1 s, no hardware
```

- `test/test_native/test_web_api.cpp` drives `api::dispatch()` for every
  registry entry against a recording fake backend: validation, codes, bodies.
- `test/test_native/test_web_contract.cpp` reads `data/index.html` and
  `data/app.js` and checks every inline handler and every `/api/` URL against
  the registry, both ways.
- `test/test_native/test_web_json.cpp`, `test_json_writer.cpp`,
  `test_race_export.cpp` pin the response shapes and the buffer limits.
