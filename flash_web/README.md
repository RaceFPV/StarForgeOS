# StarForgeOS web flasher

A static site that flashes the ESP32-S3-Touch-LCD-2 host from the browser over
USB — [esp-web-tools](https://github.com/esphome/esp-web-tools) (WebSerial +
esptool-js). No Electron, no installed app, no Python.

Published to GitHub Pages by `.github/workflows/flash-site.yml` on every release:
**https://racefpv.github.io/StarForgeOS/**

## How it works

- `index.html` — the page: version picker + the `<esp-web-install-button>`.
- `make_manifest.py <site_dir> <tag> [...]` — writes `manifests/<tag>.json` (the
  esp-web-tools manifest: ESP32-S3, four parts) and `versions.json` (newest
  first). The workflow calls it after unpacking that release's
  `StarForge-esp32-s3-touch.zip` under `firmware/<tag>/`.
- Flash offsets (the S3 layout — the C5's bootloader is at 0x2000, not here):

  | file | offset |
  |---|---|
  | `bootloader.bin` | `0x0` |
  | `partitions.bin` | `0x8000` |
  | `firmware.bin` | `0x10000` |
  | `spiffs.bin` | `0x290000` |

## Local preview

```bash
mkdir -p /tmp/sf-site/firmware/vX.Y.Z
cp index.html make_manifest.py /tmp/sf-site/
unzip -o build/StarForge-esp32-s3-touch.zip -d /tmp/sf-site/firmware/vX.Y.Z
python3 /tmp/sf-site/make_manifest.py /tmp/sf-site vX.Y.Z
cd /tmp/sf-site && python3 -m http.server 8000   # http://localhost:8000
```

`localhost` counts as a secure context, so WebSerial works there.

## Browser support

Desktop Chrome and Edge (Chromium) only — WebSerial is not in Firefox or Safari.
The board must be plugged in over a data-capable USB-C cable; on Linux the user
needs access to the port (`dialout` group or a udev rule).

## What it does not do

- It does not flash the C5 daughterboard — that is a separate board running
  [starforge-legacy](https://github.com/RaceFPV/starforge-legacy).
- It does not build firmware: the bins come from the release assets.
