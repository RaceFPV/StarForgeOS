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

`build/lcdsim --help` prints the list. Touch and state:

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
| `labels` | print every visible label with its box: `label x=.. y=.. "text"` |
| `clicks` | print every visible clickable object with its centre (`center=CX,CY`) - the tap targets |
| `grid on|off` | overlay a 20 px coordinate grid (100 px lines brighter) on shots; never on `expect px` |
| `paint` | fill the framebuffer white behind LVGL's back (stale-pixel tests) |
| `racetick` | `showSeatsScreen()` with `rendering_in_progress = 1` (drops the full-screen invalidate, like the cross-task load at boot) |
| `rssi N V` | set pilot N's RSSI (for the config page threshold graph) |
| `mhz N MHZ` | set pilot N's frequency (grid tile channel label) |
| `laps N L [LAST BEST]` | set pilot N's lap count / last / best (ms) |
| `hist T1 .. T5` | the selected pilot's lap-time list (ms) |
| `thr V` | the sim's global threshold (one number; exit = enter - 6) |
| `bat P` | feed a battery reading (percent; 0 = no battery, grey `0%`) |
| `cd N` | set the sim's countdown pref (5 / 10 / 15 s), like the web select |
| `welcome` | (also) show the boot prompt |
| `spiffs reset` | wipe the sim's persisted prefs (`/tmp/lcdsim_spiffs/*`, e.g. brightness) |
| `help` | print the command list |

Self-checks - a script fails (exit code 1) when any of these fail:

| Command | What |
|---|---|
| `expect page NAME` | visible screen is `timer` / `grid` / `config` / `pilot` / `welcome` (`LcdUI::screenName()`) |
| `expect text SUBSTR` | some visible label contains SUBSTR |
| `expect notext SUBSTR` | no visible label contains SUBSTR |
| `expect px X Y RRGGBB` | framebuffer pixel at X,Y (RGB565 tolerance 8/channel; `#` optional) |
| `expect countdown on|off`, `expect finish on|off` | overlay state |
| `waitfor MS page NAME` / `text SUBSTR` / `countdown on|off` / `finish on|off` | pump up to MS until true; timeout fails the script |
| `golden NAME [record]` | compare the frame hash with `goldens/screens.txt` (see below) |
| `diff NAME [MAXPX]` | compare with `build/out/NAME.bmp` (a previous `shot`); prints the differing-pixel count, writes `NAME.diff.bmp` (red = changed, dimmed = same); fails over MAXPX (default 0) |

Unknown commands also count as failures. A run ends with
`sim: N check(s), M failed` and exit code 1 if M > 0.

`scripts/readme_timer.txt`, `readme_grid.txt` and `readme_config.txt` build the
three screenshots the README shows (`docs/images/screen-*.png`, 2x PNG).

## Goldens

`goldens/screens.txt` holds one `fnv1a64` frame hash per named screen state
(`timer`, `grid`, `config`, `pilot`, `welcome`, see `scripts/goldens.txt`).
`golden NAME`:

- no entry yet -> records it (`golden NAME: recorded ... (new)`), passes;
- matches -> `golden NAME: ok`;
- differs -> fails and saves the frame as `build/out/NAME.golden.bmp` to look at.

After a deliberate UI change re-record with `golden NAME record` (one screen) or
`LCDSIM_UPDATE_GOLDENS=1 tools/lcd_sim/build/lcdsim ...` (all). The hashes are
plain text, so a golden change shows up as a one-line diff in git.
**A version bump is such a change**: the header strip draws `SF_FW_VERSION` on
every screen, so re-record the goldens in the same commit as the bump
(`selfcheck.txt` only asserts `4.0.0-alpha`, which survives a bump).

`scripts/selfcheck.txt` exercises the check commands (must pass);
`scripts/expect_fail.txt` is a deliberately failing script (the exit code must
be 1 - run it from a shell script so `$?` is readable, wsl.exe eats it).

## Improvement requirements (backlog)

Done in the self-check pass: script-level assertions with a real exit code,
frame-hash goldens, pixel `diff` with a heat map, `labels` / `clicks` dumps for
tap targets, `grid` overlay, `spiffs reset`, `--help`, and `LcdUI::screenName()`
/ `countdownActive()` / `finishActive()` accessors.

Still wanted, roughly in value order:

1. **PNG shots.** `shot` writes a 230 KB 24-bit BMP and the README PNGs are made
   with PIL outside the sim. A minimal PNG writer (stored-deflate blocks need no
   zlib) would make shots directly embeddable and halve the goldens' size if they
   ever become images instead of hashes.
2. **Frame sequences (GIF/APNG).** A still cannot show a transition bug: the
   countdown 10 -> 9, the Finish overlay, a seat flash, the dim wake. A
   `record NAME MS COUNT` that writes frames + a simple animated GIF would make
   those reviewable without a board.
3. **Richer fake inputs**: `charging on|off` (updateBattery's third arg is
   always false today), explicit voltage (`vbatt 3.4` - the "no battery" rule
   is voltage < 1.0 V), brightness readback, and a `longpress X Y MS` helper
   for hold-to-act controls.
4. **Run the checks with the unit tests.** `pio test -e native` cannot build the
   LVGL host binary today, so the sim scripts are a separate gate. A native test
   (or CI step) that shells out to `build/lcdsim <script>` and asserts exit 0
   for `selfcheck.txt` / `goldens.txt` would put the LCD scripts in the same
   pass/fail line as the 113 host tests.
5. **Diff by region.** `diff` reports one number; printing the bounding box of
   the change (or a per-band histogram) would say *where* a layout moved, which
   is the common review question. Also a tolerance argument for 1-2 count
   anti-aliasing noise.
6. **Redraw budget counter.** The grid/pilot screens were optimised to stop
   repainting identical pixels; a `perf MS` command that counts pixels handed to
   `my_disp_flush` (and `lv_label_set_text` allocations) over a quiet interval
   would turn "does an idle screen cost anything?" into an assertable number.
7. **Random-input stress.** A `fuzz SEED N` that throws N random taps/swipes
   and asserts the screen stays one of the known names and nothing crashes -
   cheap crash coverage for the swipe/tap guards.
8. **Other panel sizes.** The framebuffer, `capture_rgb`, the grid overlay and the
   coordinates in the scripts are hard-coded 240x320 (Waveshare S3-Touch). The
   JC2432W328C is 320x240 landscape; a `--size WxH`/board flag would let one
   script set drive both (LVGL's `lv_disp_drv_t` already has the resolution).
9. **Real-time pacing** (low value): the sim runs thousands of sim-ms per
   wall-second; only if animation timing ever has to be judged by eye.
10. **Sound**: 4.x has no device audio (`ENABLE_AUDIO` is 0), so there is
    nothing to fake - kept here so nobody adds an audio stub without asking.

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
