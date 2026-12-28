# LCD simulator (host)

Drives the real `src/ui/lcd_ui.cpp` on the host: the same LVGL (from the
PlatformIO libdeps, compiled for the host with `src/ui/lv_conf.h`) and the same
`LcdUI`, with small stubs for the ESP-IDF pieces (hal, `lcd_panel`, the CST820
touch, the SPIFFS path). It renders into the same 240x320 direct-mode
framebuffer the ESP32-S3-Touch build uses, dumps it as a BMP, and feeds touch
from a script - so screens, taps and swipes can be inspected without a board.

Not part of CI and not compiled by PlatformIO; it is a development tool.

## Build and run

```bash
pio run -e esp32-s3-touch        # once: puts lvgl in .pio/libdeps
tools/lcd_sim/build.sh           # builds tools/lcd_sim/build/lcdsim
tools/lcd_sim/build/lcdsim tools/lcd_sim/scripts/basic.txt
```

`shot NAME` writes `tools/lcd_sim/build/out/NAME.bmp` relative to the repo
root, so run the binary from the repo root. Firmware `log_*` output goes to
stderr prefixed `fw|`; the script echo and probe output go to stdout.

## Script commands

| Command | What |
|---|---|
| `wait MS` | advance time, finger up |
| `down X Y` / `move X Y` / `up` | raw touch control |
| `tap X Y [HOLD_MS]` | press, hold (default 60), release |
| `swipe X1 Y1 X2 Y2 [STEPS] [MS]` | press, glide in STEPS moves MS apart, release |
| `shot NAME` | write the framebuffer to `build/out/NAME.bmp` |
| `pilots N` | fake session: pilot count 1..8 |
| `sel N` | fake session: selected pilot (0-based) |
| `race on|off` | fake session: race armed |
| `ask on|off` | fake `user_prefs::askPilotsOnBoot()` (like the web checkbox) |
| `welcome [N]` | show the "How many pilots?" screen |
| `probe X Y` | print which object the hit test would pick at X,Y |
| `tree` | dump the active screen's object tree (coords, clickable, hidden, bubble) |
| `paint` | fill the framebuffer white behind LVGL's back (stale-pixel tests) |
| `racetick` | `showSeatsScreen()` with `rendering_in_progress = 1` (drops the full-screen invalidate, like the cross-task load at boot) |
| `rssi N V` | set pilot N's RSSI (for the config page threshold graph) |
| `mhz N MHZ` | set pilot N's frequency (grid tile channel label) |
| `laps N L [LAST BEST]` | set pilot N's lap count / last / best (ms) |
| `hist T1 .. T5` | the selected pilot's lap-time list (ms) |
| `thr V` | the sim's global threshold (one number; exit = enter - 6) |
| `bat P` | feed a battery reading (percent; 0 shows `---`) |
| `cd N` | set the sim's countdown pref (5 / 10 / 15 s), like the web select |

`scripts/readme_timer.txt`, `readme_grid.txt` and `readme_config.txt` build the
three screenshots the README shows (`docs/images/screen-*.png`, 2x PNG).

The fake session mirrors what `standalone_mode::process()` feeds the LCD every
100 ms (3 pilots by default on Raceband R1 / R4 and F2, RSSI 132/96/64).
`pump_ms()` calls `LcdUI::uiTick()` - the same body the board's `uiTask` runs
(LVGL handler, countdown/finish, pending full repaint, blit, dim) - so a
change in the task loop shows up here too. `scripts/race_grid.txt` reproduces
the dropped-invalidation case (`_lv_inv_area()` ignores invalidations while a
render is in progress; the grid load at boot comes from the other task).

## Notes / pitfalls

- `esp_timer.h`, `esp_heap_caps.h`, `freertos/*` under `stubs/` exist only so
  `lcd_ui.cpp` and LVGL compile off-target; `sim_now_us` is the clock.
- The BMP is RGB565 byte-swapped back (LV_COLOR_16_SWAP=1), 24-bit, bottom-up.
- A tap only reaches a widget's callback if the widget (or the ancestor it
  bubbles from) owns the hit test: `probe X Y` is the fastest way to see why a
  tap is ignored (e.g. a clickable child like a `lv_bar` stealing the touch).
