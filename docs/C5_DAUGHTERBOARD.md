# C5 daughterboard: wire it, and flashing it from the host

Every StarForgeOS 4.x host board feeds an ESP32-C5 daughterboard running
[starforge-legacy](https://github.com/RaceFPV/starforge-legacy). This is the
open-source path: any board, any builder, no jumpers and no configuration.

## Wire it

Power off before connecting. Cross TX and RX, and bring the two control lines
(C5 **EN** and **IO9**) so the host can reset the C5 into its serial bootloader:

| host signal | C5 (Seeed XIAO ESP32-C5) | why |
|---|---|---|
| TX | D4 — GPIO23 (C5 RX) | link data |
| RX | D5 — GPIO24 (C5 TX) | link data |
| C5_RESET | **EN** | pull low = reset the C5 |
| C5_BOOT | **IO9** | low at reset = ROM serial bootloader |
| 5V | 5V / VUSB | radio burst needs 5 V, not 3V3 |
| GND | GND | |

Pin pairs per host board (every one of these GPIOs is free of any other task on
that board after the RX5808 pins were removed):

| board (env) | TX | RX | C5_RESET | C5_BOOT |
|---|---|---|---|---|
| esp32-s3-touch (Waveshare S3-Touch) | 43 | 44 | 17 | 18 |
| jc2432w328c | 16 | 17 | 4 | 21 (shares the unused touch INT) |
| esp32-s3 (DevKitC) | 11 | 12 | 10 | 4 |
| esp32-s3-t-energy | 5 | 6 | 7 | 4 |
| esp32dev | 23 | 18 | 5 | 4 |
| esp32-c3 | 6 | 7 | 4 | 3 |
| esp32-c6 | 6 | 7 | 4 | 5 |

The four wires used in 3.x (TX, RX, 5V, GND) still work for running the link;
the two control wires are what let the host **flash the C5** without the
daughterboard's own USB port (which a custom board may not have).

Two things that will bite you:

- **Crossed, not straight.** Host TX must reach the C5's RX. The silkscreen
  names are the pin's own direction, not the signal's.
- **5 V, never 3V3.** The C5's radio pulls a start-up burst the host's regulator
  cannot supply; FPVGate hit this and documented a board that never finished
  booting. Signal levels are 3.3 V logic either way.

The C5 reaches the UART through GPIO23/24 rather than its TX/RX pads (D6/D7).
Both wirings are supported by the C5 firmware, so either harness works — the
adopted pair is reported to the host and shown in the status.

## Flash both ends

1. **Host**: the [browser flasher](https://starforge.racefpv.io/) — Device →
   **StarForgeOS host — Waveshare ESP32-S3-Touch-LCD-2** (other boards: build
   their env and `pio run -e <env> -t upload`, see the board page). On the touch
   board the console is on USB Serial/JTAG so the link can own GPIO43/44.
2. **C5**: flash starforge-legacy from the same flasher — Device →
   **starforge-legacy — C5 daughterboard**, over the C5's own USB-C (unplug it
   from the host first). Not yet implemented: flashing it from the host over the
   link UART using the C5_RESET / C5_BOOT lines above. A board running
   RotorHazard-only firmware will not answer the link; that is not a wiring fault.

## What good looks like

On the host console, within a second of boot:

```
link up: TX=43 RX=44 921600 baud
daughterboard up: C5 2.3.x, 8/8 seats, link_pair=1
```

and in `/api/status`:

```json
"receiver": "c5", "seats": 8, "receiver_lost": false
```

`receiver: "none"` means the link has not answered yet — check the four wires
before anything else.

## Limits worth knowing

- One to eight seats, from the node's `seats_max`.
- RotorHazard still works over USB from the same C5 — one firmware serves both
  (while StarForgeOS is driving a C5MK-protocol node its USB port cannot also
  serve RotorHazard).
- Thresholds are stored on the host and pushed on every connect; the node keeps
  its own defaults until then. `POST /api/calibrate` (Measure noise floor)
  derives the pair from what the seats actually hear.

## The web page needs its own flash

The page is served from SPIFFS, not from the application image. Flashing only
`firmware.bin` leaves the API working and `index.html` missing - the browser gets
`index.html not found` and everything looks like a firmware fault while `/api/status`
answers perfectly.

```bash
pio run -e esp32-s3-touch -t buildfs
esptool -p <port> -b 921600 write-flash 0x290000 .pio/build/esp32-s3-touch/spiffs.bin
```

Two traps:

- `platformio -t buildfs` sizes the image from the board default. Read the real
  partition table with `esptool read_flash 0x8000 0xC00 pt.bin` and
  `gen_esp32part.py pt.bin`; on the S3-touch it is `spiffs @ 0x290000, 1408K`.
- The server sends `Cache-Control: max-age=300`, so an edited CSS/JS looks
  unchanged for five minutes. Cache-bust when checking.

After a correct flash the boot log says `SPIFFS Partition: ... bytes used` with a
non-zero figure.
