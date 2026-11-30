# C5 daughterboard: four wires and two flashes

Turn an ESP32-C5 into the receiver for a Waveshare ESP32-S3-Touch-LCD-2 running
StarForgeOS. This is the open-source path: any board, any builder, no jumpers and
no configuration.

## Wire it

Power off before connecting. Four wires, cross TX and RX:

| StarForgeOS host (Waveshare S3) | C5 (Seeed XIAO ESP32-C5) |
|---|---|
| **TX** — GPIO43 | **D4** — GPIO23 (C5 RX) |
| **RX** — GPIO44 | **D5** — GPIO24 (C5 TX) |
| **5V** | **5V / VUSB** |
| **GND** | **GND** |

Two things that will bite you:

- **Crossed, not straight.** Host TX must reach the C5's RX. The silkscreen
  names are the pin's own direction, not the signal's.
- **5 V, never 3V3.** The C5's radio pulls a start-up burst the S3's regulator
  cannot supply; FPVGate hit this and documented a board that never finished
  booting. Signal levels are 3.3 V logic either way.

The C5 reaches the UART through GPIO23/24 rather than its TX/RX pads (D6/D7).
Both wirings are supported by the C5 firmware, so either harness works — the
adopted pair is reported to the host and shown in the status.

## Flash both ends

1. **Host**: `pio run -e esp32-s3-touch -t upload` (or the flasher). The console
   moved to USB Serial/JTAG so the link can own UART0 — open the USB port to see
   logs, which is also how this board is flashed.
2. **C5**: flash the StarForge link firmware. A board running RotorHazard-only
   firmware will not answer; that is not a wiring fault.

## What good looks like

On the host console, within a second of boot:

```
link up: TX=43 RX=44 921600 baud
daughterboard up: C5 2.1.x, 8/8 seats, link_pair=1
receiver: c5, 8 seats (answered HELLO)
```

and in `/api/status`:

```json
"receiver": "c5", "seats": 8, "receiver_lost": false
```

If it says `receiver: spi (no daughterboard answered)`, the host fell back to its
own RX5808 pins — check the four wires before anything else.

## Choosing the receiver

Auto is the default: the host probes for a daughterboard for 1.5 s at boot and
settles once — C5 if it answers, otherwise the SPI path. It never changes its
mind on its own, and losing a C5 mid-session is reported as *lost*, not quietly
handed to the other path.

A persisted override exists (NVS key `rx_src` in namespace `sfos`:
`0` auto, `1` spi, `2` c5) because the probe cannot distinguish "nothing
connected" from "connected, but flashed with firmware that does not speak this
protocol". Following FPVGate's precedent, the setting is exposed as *Reception:
Auto / C5 daughterboard / RX5808 (SPI)*.

## Limits worth knowing

- The SPI path is one seat; the C5 path is one to eight. The UI reads the seat
  count from whichever source is active.
- RotorHazard still works over USB from the same C5 — one firmware serves both.
- Scope of the current link: discovery, seat count, version and the status
  surfaces. Thresholds, arming, pass events and clock sync are defined on the
  wire and land in P1/P2.

## The web page needs its own flash

The page is served from SPIFFS, not from the application image. Flashing only
`firmware.bin` leaves the API working and `index.html` missing - the browser gets
`index.html not found` and everything looks like a firmware fault while `/api/status`
answers perfectly.

Build and flash it as well:

```bash
# SPIFFS image sized to the *device's* partition table (1408K at 0x290000)
pio run -e esp32-s3-touch -t buildfs
esptool -p <port> -b 921600 write-flash 0x290000 .pio/build/esp32-s3-touch/spiffs.bin
```

Two traps:

- `platformio -t buildfs` sizes the image from the board default, and
  `partitions_custom.csv` is not what the board is running. Read the real table
  with `esptool read_flash 0x8000 0xC00 pt.bin` and
  `gen_esp32part.py pt.bin`; on this board it is `spiffs @ 0x290000, 1408K`.
- The server sends `Cache-Control: max-age=300`, so an edited CSS/JS looks
  unchanged for five minutes. Cache-bust when checking.

After a correct flash the boot log says `SPIFFS Partition: ... bytes used` with a
non-zero figure, and `8P` tiles appear with live levels.

## Multi-pilot is a build flag

`SF_MULTIPILOT` gates the whole feature - session layer, link, web grid, LCD
grid. It is set for the touch board only. `nuclearcounter` and the other RX5808
builds compile it out and behave exactly as before, which is the point: the
existing timer path is not being rewritten to serve this.
