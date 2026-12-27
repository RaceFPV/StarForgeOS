# StarForge - ESP32 Drone Race Timing System

**A Wi-Fi FPV race timer**, version 4.0.0-alpha.1. The firmware is native ESP-IDF. Power it on, join the access point, and time laps from a phone or laptop.

**4.x is the C5 daughterboard line.** StarForgeOS now runs on one host board — the Waveshare ESP32-S3-Touch-LCD-2 — with an ESP32-C5 daughterboard running
[starforge-legacy](https://github.com/RaceFPV/starforge-legacy) as the receiver: up to eight pilots, per-seat RSSI, per-seat lap timing.

> **RX5808 / NovaCore:** v3.2.0 is the last release that supports an RX5808 module. That line is frozen on the `release/3.2` branch (`git checkout v3.2.0`).

## 🏁 Wi-Fi Racing
- **Instant setup** - Just power on and connect to WiFi
- **Beautiful web interface** - Works on any device (phone, tablet, laptop)
- **Up to 8 pilots** - pilot grid, per-seat RSSI and lap times, on the page and on the touchscreen
- **Audio announcements** - Lap times announced via browser speech synthesis
- **Six bands** - A, B, E, F, Raceband and LowRace, straight from the firmware band table
- **No server required** - Everything runs on the ESP32

## 🛠️ Quick Start

**Want a fully assembled version?** Pre-built boards are available at [racefpv.io](https://racefpv.io)

1. Flash the host: `StarForge-esp32-s3-touch.zip` from the latest release (or `pio run -e esp32-s3-touch --target upload`)
2. Flash the daughterboard with starforge-legacy — [four wires and two flashes](docs/C5_DAUGHTERBOARD.md)
3. Power on, connect to WiFi network "SFOS-XXXX", open http://sfos.local
4. Tap a pilot tile (or use the page), pick frequencies, start racing

## 📋 Supported boards (4.x)
StarForgeOS 4.x drives an **ESP32-C5 daughterboard** (starforge-legacy) on these ESP32 host boards. Each board page has a wiring diagram and pin table: [docs/boards/](docs/boards/README.md).

| Board | env | Screen | Battery | C5 link TX/RX | C5 EN/IO9 |
|---|---|---|---|---|---|
| [Waveshare ESP32-S3-Touch-LCD-2](docs/boards/esp32-s3-touch.md) | `esp32-s3-touch` | 2.0" ST7789 240x320 | yes | 43 / 44 | 17 / 18 |
| [JC2432W328C (CYD)](docs/boards/jc2432w328c.md) | `jc2432w328c` | 2.8" ST7789 240x320 | yes | 16 / 17 | 4 / 21 |
| [ESP32-S3-DevKitC-1](docs/boards/esp32-s3.md) | `esp32-s3` | - | - | 11 / 12 | 10 / 4 |
| [LilyGo T-Energy (ESP32-S3)](docs/boards/esp32-s3-t-energy.md) | `esp32-s3-t-energy` | - | yes | 5 / 6 | 7 / 4 |
| [Generic ESP32 DevKit (ESP32-WROOM-32)](docs/boards/esp32dev.md) | `esp32dev` | - | - | 23 / 18 | 5 / 4 |
| [ESP32-C6 (any devkit)](docs/boards/esp32-c6.md) | `esp32-c6` | - | - | 6 / 7 | 4 / 5 |
| [ESP32-C3 (SuperMini / DevKit)](docs/boards/esp32-c3.md) | `esp32-c3` | - | - | 6 / 7 | 4 / 3 |

**Dropped at 4.0:** RX5808 / NovaCore support, `esp32-s2`, `esp32dev-2mb`, `nuclearcounter`, `esp32-c3-zero`, `esp32-c3-supermini`. RX5808 owners: use [v3.2.0](https://github.com/RaceFPV/StarForgeOS/releases/tag/v3.2.0) (`release/3.2`).


## 🔧 Technical Details

- **[Quick Start Guide](docs/QUICKSTART.md)** - step-by-step first boot
- **[C5 daughterboard](docs/C5_DAUGHTERBOARD.md)** - wiring and flashing the receiver side
- **[Web Control API](docs/WEB_API.md)** - one endpoint per web control, and how the page and the API are tested against each other
- **[Testing](docs/TESTING.md)** - host suite (`pio test -e native`), build gate; coverage and findings in [docs/TEST_AUDIT.md](docs/TEST_AUDIT.md)
- **[Agent guide](AGENTS.md)** - repo map, hard rules, how to add a control or a test

## 💾 Flashing Firmware

### 🌐 Browser flasher (recommended)

Open **https://racefpv.github.io/StarForgeOS/**, click *Connect & flash* and pick the board's serial port.
Desktop Chrome or Edge only (WebSerial) — nothing to install. The site is built from `flash_web/` and
published on every release by `.github/workflows/flash-site.yml`.

### ⚙️ PlatformIO

```bash
pio run -e esp32-s3-touch --target upload      # firmware
pio run -e esp32-s3-touch --target uploadfs    # web interface (SPIFFS)
```

**Note**: Both commands are required - one uploads the firmware, the other uploads the web interface files.

## 🧪 Testing (For Developers)

```bash
pio test -e native        # the host suite: pure logic, under a second, no hardware
pio run -e esp32-s3-touch # the one firmware target
```

**[docs/TESTING.md](docs/TESTING.md)** has the rules the suite pins and the build gate.
