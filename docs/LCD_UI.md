# Touchscreen UI (LVGL)

The two host boards with a display — Waveshare **ESP32-S3-Touch-LCD-2** and the
**JC2432W328C** (CYD) — run a local UI on a 240x320 ST7789 panel, drawn with
LVGL 8.3.11. Touch is a CST816D (S3-Touch) or CST820 (CYD) at the same I2C
address, both handled by `src/hardware/CST820.*`. `ENABLE_LCD_UI` is 1 for exactly those
two boards (`src/config/config.h`, `BOARD_ESP32_S3_TOUCH` /
`BOARD_JC2432W328C`) and 0 everywhere else; the code is compiled out with
`#if ENABLE_LCD_UI`.

The same code renders on a host through [`tools/lcd_sim/`](../tools/lcd_sim/README.md)
(scripted taps, screenshots, self-checks and golden frames — no board needed).

## The screens

Every screen carries a 17 px **header strip** pinned to the top
(`LcdUI::addHeader`): `StarForgeOS` on the left, the firmware version
(`SF_FW_VERSION`) right-aligned, then the **battery percentage** in the far
right corner — text only (`87%`), and a grey `0%` until a reading arrives or
with no battery attached. A black bar plus `LV_OBJ_FLAG_FLOATING` keeps the
strip on top when a scrollable page scrolls under it; it is built last on each
screen (before `attachPageSwipe`) so it stays topmost and still bubbles presses
to the swipe tracker.

Pages form a swipe chain: **timer (default) → grid → config** on a left swipe;
a right swipe walks back and stops at the timer. With one pilot the grid page is
skipped (timer ↔ config).

### Timer (the boot page)

- **RSSI** box: the big level number, a 30-point line chart, and the `P<n>`
  badge (which pilot the pilot screen and settings act on; hidden with one
  pilot) next to the RSSI title.
- **Laps** box: the selected pilot's lap count and the race state
  (`READY` / `RACING` …).
- **START / STOP / CLEAR**: START runs the countdown at the configured length
  (5 / 10 / 15 s, numbers then `GO!` for 0.6 s), STOP cancels a countdown or
  stops the race, CLEAR zeroes the laps.
- The selected pilot's last five lap times below the buttons (`updateLapTimes`).
- The page scrolls a little (`content_height` 440) to reach the lap list.

### Grid (`showSeatsScreen`)

- One tile per pilot, 2 per row, laid out by `layoutSeatTiles(count)` below the
  header (tiles grow with fewer pilots; 8 pilots = 4 rows of 72 px).
- A tile shows the RSSI number, an RSSI bar, the channel label (`R1`) and the
  lap line. The selected pilot's tile has a selected border; a pass flashes it.
- Tap a tile: select that pilot and open its pilot screen. Swipe for page moves.

### Config (`showConfigScreen`) — the last page of the chain

Scrollable (`content_height` 536):

- **Threshold** box: `−  value  +` (5 per tap) editing the **global threshold** —
  one number (ENTER; EXIT is derived 6 below it, `sf::kExitGap`). Below it, P1's
  live RSSI trace with the ENTER level as a flat red line and an RSSI bar; the
  caption reads `P1 128 global` (or `own` when P1 has its own override).
- **Brightness** slider (10–100 %; saved to NVS a second after the last change; dims the
  backlight after 60 s without a touch, a touch restores it).
- **Pilots** stepper (1–8).
- **Ask at boot** toggle: show the "How many pilots?" screen again next boot.
- **Countdown** box: `5 s` / `10 s` / `15 s` buttons, the active one lit.

### Pilot screen (`showPilotScreen(seat)`) — tap a tile

- Title `P<n>`, then laps / best / last.
- Band row (A B E F R L and the HD row) over a channel row (1–8). A band tap
  keeps the channel number (R8 → F8); a channel tap keeps the band; either
  posts that seat's frequency (`Session::setSeatFrequency`).
- Threshold row: `−  THR 91 own  +` — that pilot's own threshold (one number,
  EXIT derived the same way). The first tap turns the effective value into an
  override; **USE GLOBAL** (visible only while overridden) clears it.
- `GRID` / `TIMER` buttons leave the screen. No page swipes here.

### Welcome ("How many pilots?")

Shown at boot while `sfos/pilots_ask` is set and the question is still pending
(`settings::pilotsPending()`, `showPilotWelcome`): 1–8 buttons with the
remembered count highlighted, plus a `DON'T ASK AGAIN` toggle. A number tap
reports the count and leaves for the timer. The config page's **Ask at boot**
toggle and the web page's checkbox flip the same pref. The web page asks the
same question (same card, **Don't ask again** box) while `/api/status` reports
`pilots_pending:true`; answering on either UI clears it, so the other prompt
goes away (a count set from the web dismisses this screen). The welcome is a
normal LVGL screen, not a boot wait — the web server is already up before it is
shown and keeps answering while it is on screen.

### Overlays

- **Countdown** (`startCountdown` / `updateCountdown`): dim overlay with the
  number; the timer's STOP cancels it.
- **Finish**: "Finish" for 2 s after the race stops.

## Interaction rules

- **Page swipes use the UI's own tracker** (`attachPageSwipe`), not
  `LV_EVENT_GESTURE` (LVGL's gesture event never fires on this panel): finger
  travel from the press point ≥ `SWIPE_PX` (24 px) with a 1.5:1 horizontal
  ratio. A drag that is neither a swipe nor a tap never opens a pilot, and a
  recognised swipe swallows its release (`_swipe_done_`) so it cannot also press
  a button.
- Scrollable pages scroll vertically. The brightness slider is excluded from the
  press-bubble so a horizontal drag on it moves the slider, not the page.
- **Screen loads can come from either task**: every `show*` sets
  `_repaint_pending_`, and `uiTick()` re-invalidates the active screen once
  after the load. Without that, an invalidation dropped while LVGL was rendering
  left the old screen's pixels in the gaps (the boot-time ghosting).
- Labels must stay ASCII (the Montserrat fonts have no other glyphs).

## Where the state comes from (and goes to)

The LCD is one client of the same state as the web page — see the "one state,
two views" note in `docs/WEB_API.md`.

- `standalone_mode::process` feeds it every 100 ms: `updateSeats`, `updateRSSI`,
  `updateLapCount`, `updateRaceStatus`, `updateThreshold`,
  `updateSeatThresholds`, `updateThresholdGraph`, `updateBattery`,
  `updateAskPilots`, `updateCountdownSeconds`, `updateLapTimes`. Widgets repaint
  only when a value actually changes.
- Every control reports through a callback that `standalone_mode` wires to
  `Session` / `settings::` — the same stores the web API writes: start / stop /
  clear, global threshold (derives EXIT), seat select, seat apply (MHz), seat
  threshold override, pilot count / don't-ask, ask-at-boot, countdown,
  brightness.
- So a change made on the web page shows up on the panel within a 100 ms pass,
  and the other way round (the page polls `/api/status` every 250 ms).

## Files

| File | Role |
|---|---|
| `src/ui/lcd_ui.{h,cpp}` | everything in this document: screens, widgets, callbacks, `uiTick()` |
| `src/ui/lv_conf.h` | LVGL configuration (fonts: montserrat 12/14/16/24/32; `LV_COLOR_16_SWAP=1`) |
| `src/hardware/lcd_panel.*` | ST7789 SPI panel (init, blit) |
| `src/hardware/CST820.*` | touch controller (I2C) |
| `src/hardware/battery_monitor.*` | battery ADC behind the header `%` |
| `src/standalone_mode.*` | owns the `LcdUI`, the 100 ms feed, the callback wiring |
| `tools/lcd_sim/` | host build of the same code: scripted touch, shots, expect / golden checks |

## Build, flash, develop

- `pio run -e esp32-s3-touch` (or `pio run -e jc2432w328c`); flash through the
  browser flasher ([README](../README.md)). The touch UI lives in the app
  image; the web page is the SPIFFS image.
- Without a board: `tools/lcd_sim/build.sh` once (needs LVGL in
  `.pio/libdeps`, so run `pio run -e esp32-s3-touch` first), then
  `tools/lcd_sim/build/lcdsim tools/lcd_sim/scripts/basic.txt`. After a UI
  change run `scripts/selfcheck.txt` and `scripts/goldens.txt`;
  `golden NAME record` (or `LCDSIM_UPDATE_GOLDENS=1`) re-baselines deliberate
  changes.
- Memory: on the S3-Touch the LVGL draw buffer is a full-screen 240x320
  allocation tried in PSRAM first (internal RAM fallback); other boards use a
  60-line static buffer. `uiTask` runs `uiTick()` (LVGL handler, countdown /
  finish, pending repaint, panel blit, brightness) in its own low-priority
  FreeRTOS task.
