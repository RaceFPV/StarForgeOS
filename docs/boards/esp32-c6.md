# ESP32-C6 (any devkit) - `esp32-c6`

| | |
|---|---|
| SoC | ESP32-C6 (single-core RISC-V, WiFi 6) |
| Display | none - headless, UI is the web page |

## Wiring: C5 daughterboard

![ESP32-C6 wiring diagram](../wiring/esp32-c6.svg)

| Host signal | Host pin | C5 (Seeed XIAO ESP32-C5) | Notes |
|---|---|---|---|
| TX | GPIO6 | D4 - GPIO23 (C5 RX) | host TX goes to the C5's RX |
| RX | GPIO7 | D5 - GPIO24 (C5 TX) | host RX goes to the C5's TX |
| C5_RESET | GPIO4 | EN | pull low to reset the C5 |
| C5_BOOT | GPIO5 | IO9 | pull low at reset = ROM serial bootloader (flashing) |
| 5V | 5V | 5V / VUSB | the C5's radio burst needs 5 V, not 3V3 |
| GND | GND | GND | common ground |

Wire the four link signals plus 5 V and GND. TX and RX are **crossed**. The two control lines are optional for running the link but required to flash the C5 from the host - see [../C5_DAUGHTERBOARD.md](../C5_DAUGHTERBOARD.md).

## Flash this board

The [browser flasher](https://starforge.racefpv.io/) — Device → **StarForgeOS host — ESP32-C6** (desktop Chrome or Edge; *Detect board* preselects it).

## Build this board (PlatformIO)

```bash
pio run -e esp32-c6 -t upload            # firmware
pio run -e esp32-c6 -t uploadfs          # web page (SPIFFS)
```

## Notes

- Headless: no LCD, the UI is the web page.
- GPIO4-7 were the RX5808 pins and are free at 4.0; GPIO0-3 are strapping pins, so they are left alone.

Back to the [board index](README.md).
