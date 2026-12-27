# Waveshare ESP32-S3-Touch-LCD-2 - `esp32-s3-touch`

| | |
|---|---|
| SoC | ESP32-S3 (dual-core, 8 MB octal PSRAM) |
| Display | 2.0" ST7789 240x320 + CST816D touch |
| LCD backlight | GPIO1 |
| LCD SPI | MOSI 38 / SCLK 39 / MISO 40 / CS 45 / DC 42 |
| Touch I2C | SDA 48 / SCL 47 |
| Battery | GPIO5, 3:1 divider |
| Power button | GPIO0 (boot) |

## Wiring: C5 daughterboard

![S3 Touch LCD-2 wiring diagram](../wiring/esp32-s3-touch.svg)

| Host signal | Host pin | C5 (Seeed XIAO ESP32-C5) | Notes |
|---|---|---|---|
| TX | GPIO43 | D4 - GPIO23 (C5 RX) | host TX goes to the C5's RX |
| RX | GPIO44 | D5 - GPIO24 (C5 TX) | host RX goes to the C5's TX |
| C5_RESET | GPIO17 | EN | pull low to reset the C5 |
| C5_BOOT | GPIO18 | IO9 | pull low at reset = ROM serial bootloader (flashing) |
| 5V | 5V | 5V / VUSB | the C5's radio burst needs 5 V, not 3V3 |
| GND | GND | GND | common ground |

Wire the four link signals plus 5 V and GND. TX and RX are **crossed**. The two control lines are optional for running the link but required to flash the C5 from the host - see [../C5_DAUGHTERBOARD.md](../C5_DAUGHTERBOARD.md).

## Flash this board

The [browser flasher](https://starforge.racefpv.io/) — Device → **StarForgeOS host — Waveshare ESP32-S3-Touch-LCD-2** (desktop Chrome or Edge; writes the firmware and the web page).

## Build this board (PlatformIO)

```bash
pio run -e esp32-s3-touch -t upload            # firmware
pio run -e esp32-s3-touch -t uploadfs          # web page (SPIFFS)
```

## Notes

- GPIO43/44 are the host's UART0 pins; the console is on USB Serial/JTAG so the link can keep them.

Back to the [board index](README.md).
