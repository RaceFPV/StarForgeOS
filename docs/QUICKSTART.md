# StarForgeOS 4.x Quick Start

StarForgeOS 4.x needs two boards: a **Waveshare ESP32-S3-Touch-LCD-2** host and an
**ESP32-C5 daughterboard** running [starforge-legacy](https://github.com/RaceFPV/starforge-legacy).

## 1. Flash the host

Plug the host in over USB-C and flash it from the browser:
<https://starforge.racefpv.io/> — Device → **StarForgeOS host — Waveshare
ESP32-S3-Touch-LCD-2**, pick the version, *Connect & flash* (desktop Chrome or
Edge; WebSerial is not in Firefox or Safari). It writes `bootloader.bin` @ 0x0,
`partitions.bin` @ 0x8000, `firmware.bin` @ 0x10000 and `spiffs.bin` (the web
page) @ 0x290000.

## 2. Wire and flash the daughterboard

Four wires (3V3, GND, TX, RX) between the host's GPIO43/44 and the C5's UART pins.
See [C5_DAUGHTERBOARD.md](C5_DAUGHTERBOARD.md). Then flash the C5 from the same
flasher: unplug it from the host, connect its own USB-C, Device →
**starforge-legacy — C5 daughterboard**, *Connect & flash*.

## 3. Power on and connect

1. The host starts a Wi-Fi access point `SFOS-XXXX` (open).
2. Open `http://sfos.local` (or `http://192.168.4.1`).
3. `/api/status` shows `receiver: "c5"` and a seat count once the daughterboard answers.

## 4. Tune and race

- **How many pilots?** At every boot the touchscreen asks how many pilots you
  are timing — tap 1–8, or tick *don't ask again* to just reuse the stored
  count. The web page asks the same question on the next poll until it has
  been answered (on either screen), with the same *don't ask again* box. The
  same choice lives under **Configuration → Pilots** on the web page (tick
  *Ask "How many pilots?" at the boot* there to clear a remembered *don't ask
  again*) and as the **Pilots** stepper on the touchscreen's config page, with
  **Ask at boot** right below it (ON brings the welcome back on the next boot,
  OFF remembers the count). Pick 1 for a solo pilot: the timer view is the
  whole UI, and the daughterboard only scans that many seats.
- **Pilots grid**: one tile per pilot. Tap a tile to select it. The touchscreen
  boots to the **timer** screen; **swipe left to move on: timer → grid →
  config** (Pilots count, start countdown 5 / 10 / 15 s, global threshold,
  brightness, ask at boot) and **swipe right to walk back**, stopping at the
  timer. Band, channel and a pilot's own threshold are set on the pilot screen
  (tap its tile).
- **Threshold**: the config page shows P1's live RSSI trace against P1's
  threshold (red line) plus an RSSI bar, so the level can be set against a
  real signal. The `-`/`+` there edit the **global threshold** — one number.
  The exit level (the level a pass releases at) always sits 6 below it, the
  same gap "Measure noise floor" produces; every pilot follows the global
  threshold unless it has its own override.
- **Pilot screen (touch)**: band row (A B E F R L and the HD row) over channel
  row (1-8); each tap sends the frequency to that seat. A threshold row
  (`- THR 120 +`) gives that pilot its own threshold — the first tap turns the
  value in effect into an override — and **USE GLOBAL** drops it again. The
  same overrides are on the web page under Configuration → Per-pilot thresholds.
- **Header strip**: every touchscreen has a slim line at the very top —
  `StarForgeOS`, the firmware version, and the battery percentage in the corner
  (grey `0%` when no battery is attached).
- **Start countdown**: 5 / 10 / 15 seconds — the Countdown box on the
  touchscreen's config page and the Start countdown select under Configuration
  on the web page set the same value.
- **Measure noise floor** (web): samples ~2 s of idle RF and sets the threshold
  (floor + 10, exit 6 lower).
- **Start Race** arms the node; laps count only while armed. The first crossing
  after the start begins the clock — it is not a lap.
- **Download Race Data**: JSON or CSV of the selected pilot's laps and RSSI trace.
