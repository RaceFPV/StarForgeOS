# StarForgeOS web flasher

A static site that flashes StarForgeOS host boards and the starforge-legacy C5
daughterboard from the browser over USB —
[esp-web-tools](https://github.com/esphome/esp-web-tools) (WebSerial +
esptool-js). No Electron, no installed app, no Python.

Published at **https://starforge.racefpv.io/** — CloudFront + S3, provisioned by
`starforge-ota`'s `infra/modules/flash-site`. GitHub Pages
(<https://racefpv.github.io/StarForgeOS/>) is only a static promo page linking
to the flasher.

## Device picker

One page, one dropdown with a group per family:

**StarForgeOS host** — one entry per board env (each board gets its own
manifest, because chip family and flash layout differ):

| env (asset `StarForge-<env>.zip`) | board | chip | bootloader | partitions | app | spiffs |
|---|---|---|---|---|---|---|
| `esp32-s3-touch` | Waveshare ESP32-S3-Touch-LCD-2 | ESP32-S3 | `0x0` | `0x8000` | `0x10000` | `0x290000` |
| `jc2432w328c` | JC2432W328C (CYD) | ESP32 | `0x1000` | `0x8000` | `0x10000` | `0x3D0000` |
| `esp32-s3` | ESP32-S3-DevKitC-1 | ESP32-S3 | `0x0` | `0x8000` | `0x10000` | `0x290000` |
| `esp32-s3-t-energy` | LilyGo T-Energy (ESP32-S3) | ESP32-S3 | `0x0` | `0x8000` | `0x10000` | `0x290000` |
| `esp32dev` | ESP32 DevKit (ESP32-WROOM-32) | ESP32 | `0x1000` | `0x8000` | `0x10000` | `0x290000` |
| `esp32-c6` | ESP32-C6 | ESP32-C6 | `0x0` | `0x8000` | `0x10000` | `0x290000` |
| `esp32-c3` | ESP32-C3 (SuperMini / DevKit) | ESP32-C3 | `0x0` | `0x8000` | `0x10000` | `0x290000` |

CYD spiffs sits at `0x3D0000` because it uses `partitions_custom.csv`.

**starforge-legacy** — ESP32-C5 receiver firmware for the Seeed XIAO ESP32-C5
daughterboard: bootloader `0x2000`, partitions `0x8000`, app `0x10000`, no
spiffs, flashed over the C5's own USB.

## Detect board (best guess)

WebSerial cannot tell boards within a chip family apart, so the dropdown stays
the source of truth. The **Detect board** button is a convenience: it opens the
chosen port at 115200, pulses DTR/RTS to reset the chip and reads ~2.5 s:

- `Board: ...` in the StarForgeOS boot banner → exact board selected
  (Waveshare ESP32-S3-Touch-LCD-2, JC2432W328C, LilyGo T-Energy, ESP32-C6,
  ESP32-C3, Generic ESP32);
- no app banner (blank board or other firmware) → the ROM banner
  (`ESP-ROM:esp32s3-…`, `esp32-…`, `esp32c3-…`, `esp32c6-…`, `esp32c5-…`) gives
  the chip family: ESP32-C5 → legacy, C3 → `esp32-c3`, C6 → `esp32-c6`,
  ESP32-S3 → `esp32-s3-touch` (defaulted among three S3 boards),
  ESP32 → `esp32dev`.

It only preselects the dropdown; the user can always change it.

## How it works

- `index.html` — Device + version pickers, the `<esp-web-install-button>`, the
  Detect board button, and the anonymous flash-statistics beacon (polls the
  install dialog's `_installState`, `POST /e` on finished/error; footer count
  from `GET /stats`).
- `make_manifest.py [--board ENV] <site_dir> <tag> [...]` — host manifests:
  `<site_dir>/manifests/<env>/<tag>.json` + `<site_dir>/versions.json`
  (default board `esp32-s3-touch`).
  `make_manifest.py --legacy <site_dir> <tag> [...]` — legacy manifest:
  `<site_dir>/manifests/<tag>.json` + `<site_dir>/versions.json`.
- Part paths are relative to the manifest URL (`../../firmware/<env>/<tag>/x`
  for host, `../firmware/<tag>/x` for legacy) because esp-web-tools resolves
  them with `new URL(part.path, manifestUrl)`.
- Manifests set `new_install_improv_wait_time: 0` — the firmware has no Improv
  Wi-Fi, and without it the dialog's failed Improv probe leaves the serial port
  closed, breaking its built-in Logs & Console.

## Site layout

```
index.html
versions.json                       host tags (shared by all seven boards)
manifests/<env>/<tag>.json          one manifest per host board
firmware/<env>/<tag>/*.bin
legacy/versions.json                starforge-legacy tags
legacy/manifests/<tag>.json         legacy manifest (ESP32-C5)
legacy/firmware/<tag>/*.bin
```

## Deploying

From a `starforge-ota` checkout (needs AWS credentials and `gh`):

```bash
./infra/scripts/deploy-flash-site.sh                                    # newest of each family
./infra/scripts/deploy-flash-site.sh --host v4.0.0-alpha.1 --legacy v2.3.3
./infra/scripts/deploy-flash-site.sh v4.0.0-alpha.5                      # bare tags = host
```

Defaults pick the most recently published release carrying
`StarForge-esp32-s3-touch.zip` (StarForgeOS) and `StarForge-esp32-c5-xiao.zip`
(starforge-legacy). For the host it downloads every `StarForge-<env>.zip`
(7 boards) for each tag, writes the manifests, syncs the site to the flash-site
bucket (`--delete`) and invalidates CloudFront.

The statistics collector is the same module's Lambda: `POST /e` (one flash
event, `chip` = the board's chip family) and `GET /stats` (aggregates, cached a
minute at the edge). Both sit behind CloudFront with AWS WAF rate limits, and
the handler refuses anything without the origin-verify header CloudFront adds
— so a direct call to the function URL does nothing.

## Local preview

```bash
mkdir -p /tmp/sf-site/firmware/esp32-s3-touch/vX.Y.Z
cp index.html make_manifest.py /tmp/sf-site/
unzip -o StarForge-esp32-s3-touch.zip -d /tmp/sf-site/firmware/esp32-s3-touch/vX.Y.Z
python3 /tmp/sf-site/make_manifest.py --board esp32-s3-touch /tmp/sf-site vX.Y.Z
cd /tmp/sf-site && python3 -m http.server 8000   # http://localhost:8000
```

`localhost` counts as a secure context, so WebSerial works there. The stats
beacon and count quietly do nothing locally (`/e` and `/stats` 404 there).

## Browser support

Desktop Chrome and Edge (Chromium) only — WebSerial is not in Firefox or Safari.
The board must be plugged in over a data-capable USB-C cable; on Linux the user
needs access to the port (`dialout` group or a udev rule).

## What it does not do

- It does not build firmware: the bins come from the release assets.
- It does not flash the C5 through the host's UART — that host-driven path
  (C5_RESET / C5_BOOT + esptool protocol on the S3) is not implemented yet.
