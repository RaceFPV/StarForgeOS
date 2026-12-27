# StarForgeOS 4.x Quick Start

StarForgeOS 4.x needs two boards: a **Waveshare ESP32-S3-Touch-LCD-2** host and an
**ESP32-C5 daughterboard** running [starforge-legacy](https://github.com/RaceFPV/starforge-legacy).

## 1. Flash the host

```bash
pio run -e esp32-s3-touch --target upload      # firmware
pio run -e esp32-s3-touch --target uploadfs    # web page (SPIFFS)
```

Or use the `StarForge-esp32-s3-touch.zip` from the release: `bootloader.bin` @ 0x0,
`partitions.bin` @ 0x8000, `firmware.bin` @ 0x10000, `spiffs.bin` @ 0x290000.

## 2. Wire and flash the daughterboard

Four wires (3V3, GND, TX, RX) between the host's GPIO43/44 and the C5's UART pins.
See [C5_DAUGHTERBOARD.md](C5_DAUGHTERBOARD.md).

## 3. Power on and connect

1. The host starts a Wi-Fi access point `SFOS-XXXX` (open).
2. Open `http://sfos.local` (or `http://192.168.4.1`).
3. `/api/status` shows `receiver: "c5"` and a seat count once the daughterboard answers.

## 4. Tune and race

- **Pilots view**: eight tiles, one per seat. Tap a tile to select it.
- **Pilot screen (touch)**: band row (A B E F R L) over channel row (1-8); each tap
  sends the frequency to that seat.
- **Measure noise floor** (web): samples ~2 s of idle RF and sets ENTER/EXIT.
- **Start Race** arms the node; laps count only while armed. The first crossing
  after the start begins the clock — it is not a lap.
- **Download Race Data**: JSON or CSV of the selected pilot's laps and RSSI trace.
