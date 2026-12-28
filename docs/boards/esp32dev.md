# Generic ESP32 DevKit (ESP32-WROOM-32) - `esp32dev`

| | |
|---|---|
| SoC | ESP32 (dual-core) |
| Display | none - headless, UI is the web page |
| USB | CP2102 / CH340 on UART0 |

## Wiring: C5 daughterboard

![ESP32 DevKit wiring diagram](../wiring/esp32dev.svg)

| Host signal | Host pin | C5 (Seeed XIAO ESP32-C5) | Notes |
|---|---|---|---|
| TX | GPIO23 | D4 - GPIO23 (C5 RX) | host TX goes to the C5's RX |
| RX | GPIO18 | D5 - GPIO24 (C5 TX) | host RX goes to the C5's TX |
| C5_RESET | GPIO5 | EN | pull low to reset the C5 |
| C5_BOOT | GPIO4 | IO9 | pull low at reset = ROM serial bootloader (flashing) |
| 5V | 5V | 5V / VUSB | the C5's radio burst needs 5 V, not 3V3 |
| GND | GND | GND | common ground |

Wire the four link signals plus 5 V and GND. TX and RX are **crossed**. The two control lines are optional for running the link but required to flash the C5 from the host - see [../C5_DAUGHTERBOARD.md](../C5_DAUGHTERBOARD.md).

## Flash this board

The [browser flasher](https://starforge.racefpv.io/) — Device → **StarForgeOS host — ESP32 DevKit (ESP32-WROOM-32)** (desktop Chrome or Edge; *Detect board* preselects it).

## Build this board (PlatformIO)

```bash
pio run -e esp32dev -t upload            # firmware
pio run -e esp32dev -t uploadfs          # web page (SPIFFS)
```

## Notes

- Headless: no LCD, the UI is the web page.
- GPIO34-39 are input-only on the ESP32 - never pick them for C5_RESET/C5_BOOT.

Back to the [board index](README.md).
