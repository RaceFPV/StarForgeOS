# StarForgeOS web flasher

A static site that flashes **two** ESP32 targets from the browser over USB —
[esp-web-tools](https://github.com/esphome/esp-web-tools) (WebSerial +
esptool-js). No Electron, no installed app, no Python.

- **StarForgeOS host** — Waveshare ESP32-S3-Touch-LCD-2 (`chipFamily` ESP32-S3)
- **starforge-legacy** — ESP32-C5 receiver firmware for the Seeed XIAO
  ESP32-C5 daughterboard (`chipFamily` ESP32-C5, over the C5's own USB). The
  esptool-js bundled with esp-web-tools v10 has an ESP32-C5 chip module.

Published at **https://starforge.racefpv.io/** — CloudFront + S3, provisioned by
`starforge-ota`'s `infra/modules/flash-site`. GitHub Pages
(<https://racefpv.github.io/StarForgeOS/>) is only a static promo page linking
to the flasher.

## How it works

- `index.html` — the page: Device + version pickers, the
  `<esp-web-install-button>`, and the anonymous flash-statistics beacon (polls
  the install dialog's `_installState`, `POST /e` on finished/error; footer
  count from `GET /stats`).
- `make_manifest.py [--legacy] <site_dir> <tag> [...]` — writes
  `manifests/<tag>.json` + `versions.json` (newest first). Default = host
  (ESP32-S3); `--legacy` = starforge-legacy (ESP32-C5). Part paths are
  `../firmware/<tag>/x` because esp-web-tools resolves them relative to the
  manifest URL (`/manifests/<tag>.json`).
- Flash offsets:

  | family | file | offset |
  |---|---|---|
  | host (ESP32-S3) | `bootloader.bin` | `0x0` |
  | | `partitions.bin` | `0x8000` |
  | | `firmware.bin` | `0x10000` |
  | | `spiffs.bin` | `0x290000` |
  | legacy (ESP32-C5) | `bootloader.bin` | `0x2000` |
  | | `partitions.bin` | `0x8000` |
  | | `firmware.bin` | `0x10000` |

## Site layout

```
index.html
versions.json                 host tags
manifests/<tag>.json          host manifests (ESP32-S3)
firmware/<tag>/*.bin
legacy/versions.json          starforge-legacy tags
legacy/manifests/<tag>.json   legacy manifests (ESP32-C5)
legacy/firmware/<tag>/*.bin
```

## Deploying

From a `starforge-ota` checkout (needs AWS credentials and `gh`):

```bash
./infra/scripts/deploy-flash-site.sh                                    # newest of each family
./infra/scripts/deploy-flash-site.sh --host v4.0.0-alpha.1 --legacy v2.3.3
./infra/scripts/deploy-flash-site.sh v4.0.0-alpha.2                      # bare tags = host
```

Defaults pick the most recently published release carrying the bundle the
flasher needs: `StarForge-esp32-s3-touch.zip` (StarForgeOS) and
`StarForge-esp32-c5-xiao.zip` (starforge-legacy). The script downloads the
release zip(s), writes the manifests, syncs the site to the flash-site bucket
(`--delete`) and invalidates CloudFront.

The statistics collector is the same module's Lambda: `POST /e` (one flash
event, `chip` = ESP32-S3 or ESP32-C5) and `GET /stats` (aggregates, cached a
minute at the edge). Both sit behind CloudFront with AWS WAF rate limits, and
the handler refuses anything without the origin-verify header CloudFront adds
— so a direct call to the function URL does nothing.

## Local preview

```bash
mkdir -p /tmp/sf-site/firmware/vX.Y.Z /tmp/sf-site/legacy/firmware/v2.3.3
cp index.html make_manifest.py /tmp/sf-site/
unzip -o build/StarForge-esp32-s3-touch.zip -d /tmp/sf-site/firmware/vX.Y.Z
unzip -o StarForge-esp32-c5-xiao.zip -d /tmp/sf-site/legacy/firmware/v2.3.3
python3 /tmp/sf-site/make_manifest.py /tmp/sf-site vX.Y.Z
python3 /tmp/sf-site/make_manifest.py --legacy /tmp/sf-site/legacy v2.3.3
cd /tmp/sf-site && python3 -m http.server 8000   # http://localhost:8000
```

`localhost` counts as a secure context, so WebSerial works there. The stats
beacon and count quietly do nothing locally (`/e` and `/stats` 404 there).

## Browser support

Desktop Chrome and Edge (Chromium) only — WebSerial is not in Firefox or Safari.
The board must be plugged in over a data-capable USB-C cable; on Linux the user
needs access to the port (`dialout` group or a udev rule). For the C5: unplug
the daughterboard from the host and use the XIAO's USB-C (its native
USB-Serial/JTAG ROM bootloader).

## What it does not do

- It does not build firmware: the bins come from the release assets.
- It does not flash the C5 through the host's UART — that host-driven path
  (C5_RESET / C5_BOOT + esptool protocol on the S3) is not implemented yet.
