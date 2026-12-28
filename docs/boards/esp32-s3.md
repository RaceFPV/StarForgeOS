# ESP32-S3-DevKitC-1 - `esp32-s3`

| | |
|---|---|
| SoC | ESP32-S3 (dual-core) |
| Display | none - headless, UI is the web page |
| USB | native USB (GPIO19/20) |

## Wiring: C5 daughterboard

![S3 DevKit wiring diagram](../wiring/esp32-s3.svg)

| Host signal | Host pin | C5 (Seeed XIAO ESP32-C5) | Notes |
|---|---|---|---|
| TX | GPIO11 | D4 - GPIO23 (C5 RX) | host TX goes to the C5's RX |
| RX | GPIO12 | D5 - GPIO24 (C5 TX) | host RX goes to the C5's TX |
| C5_RESET | GPIO10 | EN | pull low to reset the C5 |
| C5_BOOT | GPIO4 | IO9 | pull low at reset = ROM serial bootloader (flashing) |
| 5V | 5V | 5V / VUSB | the C5's radio burst needs 5 V, not 3V3 |
| GND | GND | GND | common ground |

Wire the four link signals plus 5 V and GND. TX and RX are **crossed**. The two control lines are optional for running the link but required to flash the C5 from the host - see [../C5_DAUGHTERBOARD.md](../C5_DAUGHTERBOARD.md).

## Flash this board

The [browser flasher](https://starforge.racefpv.io/) — Device → **StarForgeOS host — ESP32-S3-DevKitC-1** (desktop Chrome or Edge; *Detect board* preselects it).

## Build this board (PlatformIO)

```bash
pio run -e esp32-s3 -t upload            # firmware
pio run -e esp32-s3 -t uploadfs          # web page (SPIFFS)
```

## Notes

- Headless: no LCD, the UI is the web page.
- Avoid GPIO43-46 if you use USB/JTAG.

Back to the [board index](README.md).
