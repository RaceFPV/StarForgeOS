# StarForgeOS — FPV race timing, straight from the board

**No server. No app. No account.** Power it on, join `SFOS-XXXX`, open [http://sfos.local](http://sfos.local) — up to **8 pilots** with live RSSI and lap times on your phone, tablet or the board's touchscreen.

| | |
|---|---|
| **Pilots** | 1–8 · per-seat RSSI · per-seat lap timing |
| **Bands** | every 5.8 GHz band — analog or HD |
| **Screens** | touchscreen on S3 Touch and CYD · every board has the web UI |
| **Lap calls** | browser speech — no app, no speaker wiring |
| **Receiver** | ESP32-C5 daughterboard running [starforge-legacy](https://github.com/RaceFPV/starforge-legacy) |
| **Firmware** | native ESP-IDF · v4.0.0-alpha.6 |

<p align="center">
  <img src="docs/images/screen-timer.png" width="240" alt="Timer screen: RSSI with live graph, lap count, START / STOP / CLEAR">
  <img src="docs/images/screen-pilots.png" width="240" alt="8-pilot grid: RSSI and channel per pilot">
  <img src="docs/images/screen-config.png" width="240" alt="Configuration: threshold with P1 RSSI graph, brightness, pilots, countdown">
  <br>
  <sub>ESP32-S3-Touch-LCD-2 touchscreen — timer · 8-pilot grid · configuration</sub>
</p>

## 📋 Supported boards

| Board | Screen |
|---|---|
| [Waveshare ESP32-S3-Touch-LCD-2](docs/boards/esp32-s3-touch.md) | ✅ |
| [JC2432W328C (CYD)](docs/boards/jc2432w328c.md) | ✅ |
| [ESP32-S3-DevKitC-1](docs/boards/esp32-s3.md) | — |
| [LilyGo T-Energy (ESP32-S3)](docs/boards/esp32-s3-t-energy.md) | — |
| [ESP32 DevKit (ESP32-WROOM-32)](docs/boards/esp32dev.md) | — |
| [ESP32-C6](docs/boards/esp32-c6.md) | — |
| [ESP32-C3 (SuperMini / DevKit)](docs/boards/esp32-c3.md) | — |

Each board page has its wiring diagram, pin table and build steps.

**Dropped at 4.0:** RX5808 / NovaCore · `esp32-s2` · `esp32dev-2mb` · `nuclearcounter` · `esp32-c3-zero` · `esp32-c3-supermini`.
RX5808 owners: [v3.2.0](https://github.com/RaceFPV/StarForgeOS/releases/tag/v3.2.0) (`release/3.2`) is the last release for you.

## 🛠️ Quick Start

1. **Flash the host** — [browser flasher](https://starforge.racefpv.io/), Device → **StarForgeOS host — your board** (*Detect board* preselects it; the S3 Touch is the touchscreen build).
2. **Wire the C5 daughterboard** — [four wires](docs/C5_DAUGHTERBOARD.md), then flash it from the same flasher: Device → **starforge-legacy — C5 daughterboard** (the C5's own USB-C, unplugged from the host).
3. **Power on** → join `SFOS-XXXX` → open [http://sfos.local](http://sfos.local) → pick a pilot and frequencies → race.

Pre-built boards: [racefpv.io](https://racefpv.io)

## 💾 Flashing

Everything is flashed from the browser at **<https://starforge.racefpv.io/>** — nothing to install, no Electron. Desktop **Chrome or Edge** only (WebSerial):

| Device | In the flasher | USB |
|---|---|---|
| StarForgeOS host | Device → *StarForgeOS host* — one entry per board (S3 Touch, CYD, S3, T-Energy, ESP32 DevKit, C6, C3) | the host's USB-C |
| C5 daughterboard (starforge-legacy) | Device → *starforge-legacy — C5 daughterboard* (Seeed XIAO ESP32-C5) | the C5's own USB-C, unplugged from the host |

Pick the version, hit *Connect & flash*, choose the serial port. Not sure which board is plugged in? *Detect board* reads the boot banner (or the chip on a blank board) and preselects it. PlatformIO build steps stay on each board page.

## 🧪 Testing (for developers)

```bash
pio test -e native     # host suite: pure logic, under a second, no hardware
pio run -e <env>       # any board env from the table
```

Rules the suite pins: [docs/TESTING.md](docs/TESTING.md) · coverage audit: [docs/TEST_AUDIT.md](docs/TEST_AUDIT.md).

## 🔧 Documentation

- [Quick Start Guide](docs/QUICKSTART.md) — first boot, step by step
- [Board pages](docs/boards/README.md) — wiring diagram and pins, per board
- [C5 daughterboard](docs/C5_DAUGHTERBOARD.md) — wiring and flashing the receiver
- [Touchscreen UI](docs/LCD_UI.md) — the screens, swipes and what feeds them
- [Web Control API](docs/WEB_API.md) — one endpoint per web control, tested against the page
- [LCD simulator](tools/lcd_sim/README.md) — render the touchscreen on a PC, scripted checks and goldens
- [Agent guide](AGENTS.md) — repo map, hard rules, how to add a control or a test
