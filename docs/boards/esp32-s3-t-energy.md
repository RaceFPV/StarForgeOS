# LilyGo T-Energy (ESP32-S3) - `esp32-s3-t-energy`

| | |
|---|---|
| SoC | ESP32-S3 (dual-core, battery slot) |
| Display | none - headless, UI is the web page |
| Battery | GPIO3, 2:1 divider, offset 2 |
| 18650 slot | built-in |

## Wiring: C5 daughterboard

![T-Energy wiring diagram](../wiring/esp32-s3-t-energy.svg)

| Host signal | Host pin | C5 (Seeed XIAO ESP32-C5) | Notes |
|---|---|---|---|
| TX | GPIO5 | D4 - GPIO23 (C5 RX) | host TX goes to the C5's RX |
| RX | GPIO6 | D5 - GPIO24 (C5 TX) | host RX goes to the C5's TX |
| C5_RESET | GPIO7 | EN | pull low to reset the C5 |
| C5_BOOT | GPIO4 | IO9 | pull low at reset = ROM serial bootloader (flashing) |
| 5V | 5V | 5V / VUSB | the C5's radio burst needs 5 V, not 3V3 |
| GND | GND | GND | common ground |

Wire the four link signals plus 5 V and GND. TX and RX are **crossed**. The two control lines are optional for running the link but required to flash the C5 from the host - see [../C5_DAUGHTERBOARD.md](../C5_DAUGHTERBOARD.md).

## Flash this board

The [browser flasher](https://starforge.racefpv.io/) — Device → **StarForgeOS host — LilyGo T-Energy (ESP32-S3)** (desktop Chrome or Edge; *Detect board* preselects it).

## Build this board (PlatformIO)

```bash
pio run -e esp32-s3-t-energy -t upload            # firmware
pio run -e esp32-s3-t-energy -t uploadfs          # web page (SPIFFS)
```

## Notes

- Headless: no LCD, the UI is the web page.
- Avoid GPIO43-46 for the link if you use USB/JTAG; the pins above stay free.

Back to the [board index](README.md).
