# Supported boards (StarForgeOS 4.x)

Every board below runs the 4.x C5-only firmware: no RX5808, no SPI path. Each page has the wiring diagram and the per-board pin table.

| Board | env | Display | Touch | Battery | Link TX/RX | C5 EN / IO9 |
|---|---|---|---|---|---|---|
| [Waveshare ESP32-S3-Touch-LCD-2](esp32-s3-touch.md) | `esp32-s3-touch` | 2.0" ST7789 240x320 | yes | yes | 43 / 44 | 17 / 18 |
| [JC2432W328C (CYD)](jc2432w328c.md) | `jc2432w328c` | 2.8" ST7789 240x320 | yes | yes | 16 / 17 | 4 / 21 |
| [ESP32-S3-DevKitC-1](esp32-s3.md) | `esp32-s3` | - | - | - | 11 / 12 | 10 / 4 |
| [LilyGo T-Energy (ESP32-S3)](esp32-s3-t-energy.md) | `esp32-s3-t-energy` | - | - | yes | 5 / 6 | 7 / 4 |
| [Generic ESP32 DevKit (ESP32-WROOM-32)](esp32dev.md) | `esp32dev` | - | - | - | 23 / 18 | 5 / 4 |
| [ESP32-C6 (any devkit)](esp32-c6.md) | `esp32-c6` | - | - | - | 6 / 7 | 4 / 5 |
| [ESP32-C3 (SuperMini / DevKit)](esp32-c3.md) | `esp32-c3` | - | - | - | 6 / 7 | 4 / 3 |

Dropped at 4.0: `esp32-s2`, `esp32dev-2mb`, `nuclearcounter`, `esp32-c3-zero`, `esp32-c3-supermini` (the last three only existed for a status LED / OLED once RX5808 went).

## What every board needs

- **ESP32-C5 daughterboard** running [starforge-legacy](https://github.com/RaceFPV/starforge-legacy), wired as on each board page: UART (crossed), 5 V, GND, and the two control lines (C5 EN, IO9).
- **5 V on the C5**: never 3V3 - the radio's start-up burst browns out a 3V3 feed.
- **Firmware**: the [browser flasher](https://starforge.racefpv.io/) (all seven boards — pick yours under *Device*, or hit *Detect board*), or a PlatformIO build of your board's env (`pio run -e <env>`).
