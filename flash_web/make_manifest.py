#!/usr/bin/env python3
"""Write the esp-web-tools manifests for the flash site.

    make_manifest.py [--board ENV] <site_dir> <tag> [<tag> ...]   (StarForgeOS host)
    make_manifest.py --legacy <site_dir> <tag> [<tag> ...]        (starforge-legacy)

Each tag must already have its bins at <site_dir>/firmware/<env>/<tag>/ (host)
or <site_dir>/firmware/<tag>/ (legacy).

Host boards (default board: esp32-s3-touch) differ in chip family and flash
layout, so every board gets its own manifest:

    <site_dir>/manifests/<env>/<tag>.json
    <site_dir>/versions.json                  (tags, newest first)

    env                chip       bootloader  partitions  app      spiffs
    esp32-s3-touch     ESP32-S3   0x0         0x8000      0x10000  0x290000
    jc2432w328c (CYD)  ESP32      0x1000      0x8000      0x10000  0x3D0000
    esp32-s3           ESP32-S3   0x0         0x8000      0x10000  0x290000
    esp32-s3-t-energy  ESP32-S3   0x0         0x8000      0x10000  0x290000
    esp32dev           ESP32      0x1000      0x8000      0x10000  0x290000
    esp32-c6           ESP32-C6   0x0         0x8000      0x10000  0x290000
    esp32-c3           ESP32-C3   0x0         0x8000      0x10000  0x290000

Legacy (--legacy, the C5 daughterboard on a Seeed XIAO ESP32-C5): ESP32-C5,
bootloader 0x2000, partitions 0x8000, app 0x10000, no spiffs.

Part paths are relative to the manifest URL because esp-web-tools resolves
them with new URL(part.path, manifestUrl): host manifests sit two levels deep
(manifests/<env>/<tag>.json -> ../../firmware/<env>/<tag>/x.bin), legacy
manifests one (manifests/<tag>.json -> ../firmware/<tag>/x.bin).

Run on every release deploy; it is idempotent and keeps the tags that are
already there.
"""
import json
import os
import re
import sys

# env -> (name, chip family, bootloader offset, spiffs offset, parts prefix)
HOST_BOARDS = {
    "esp32-s3-touch": ("Waveshare ESP32-S3-Touch-LCD-2", "ESP32-S3", 0x0, 0x290000),
    "jc2432w328c": ("JC2432W328C (CYD)", "ESP32", 0x1000, 0x3D0000),
    "esp32-s3": ("ESP32-S3-DevKitC-1", "ESP32-S3", 0x0, 0x290000),
    "esp32-s3-t-energy": ("LilyGo T-Energy (ESP32-S3)", "ESP32-S3", 0x0, 0x290000),
    "esp32dev": ("ESP32 DevKit (ESP32-WROOM-32)", "ESP32", 0x1000, 0x290000),
    "esp32-c6": ("ESP32-C6", "ESP32-C6", 0x0, 0x290000),
    "esp32-c3": ("ESP32-C3 (SuperMini / DevKit)", "ESP32-C3", 0x0, 0x290000),
}
LEGACY_PARTS = [
    ("bootloader.bin", 0x2000),
    ("partitions.bin", 0x8000),
    ("firmware.bin", 0x10000),
]


def version_key(tag):
    """v4.0.0-alpha.5 < v4.0.0 < v4.1.0; non-semver tags sort last."""
    m = re.match(r"^v?(\d+)\.(\d+)\.(\d+)(?:-(alpha|beta|rc)\.?(\d+))?$", tag)
    if not m:
        return (0, 0, 0, 0, 0, tag)
    major, minor, patch = int(m.group(1)), int(m.group(2)), int(m.group(3))
    pre = {"alpha": 1, "beta": 2, "rc": 3, None: 4}[m.group(4)]
    pre_n = int(m.group(5) or 0)
    return (major, minor, patch, pre, pre_n, "")


def main():
    args = sys.argv[1:]
    legacy = False
    board = "esp32-s3-touch"
    rest = []
    i = 0
    while i < len(args):
        a = args[i]
        if a == "--legacy":
            legacy = True
            i += 1
        elif a == "--board":
            board = args[i + 1]
            i += 2
        elif a.startswith("--board="):
            board = a.split("=", 1)[1]
            i += 1
        else:
            rest.append(a)
            i += 1
    if len(rest) < 2:
        sys.exit(__doc__)
    site, tags = rest[0], rest[1:]

    if legacy:
        name_fmt = "StarForge Legacy %s"
        chip = "ESP32-C5"
        parts_spec = LEGACY_PARTS
        man_dir = os.path.join(site, "manifests")
        fw_rel = "../firmware/%s/%s"
        fw_dir_fmt = os.path.join(site, "firmware", "%s")
    else:
        if board not in HOST_BOARDS:
            sys.exit("unknown board %r; one of: %s" % (board, ", ".join(HOST_BOARDS)))
        label, chip, boot_off, spiffs_off = HOST_BOARDS[board]
        name_fmt = "StarForgeOS %s (" + label + ")"
        parts_spec = [
            ("bootloader.bin", boot_off),
            ("partitions.bin", 0x8000),
            ("firmware.bin", 0x10000),
            ("spiffs.bin", spiffs_off),
        ]
        man_dir = os.path.join(site, "manifests", board)
        fw_rel = "../../firmware/" + board + "/%s/%s"
        fw_dir_fmt = os.path.join(site, "firmware", board, "%s")

    os.makedirs(man_dir, exist_ok=True)

    for tag in tags:
        fw = fw_dir_fmt % tag
        parts = []
        for name, offset in parts_spec:
            if os.path.exists(os.path.join(fw, name)):
                parts.append({"path": fw_rel % (tag, name), "offset": offset})
            else:
                print("warning: %s missing for %s (%s)" % (name, tag, board if not legacy else "legacy"), file=sys.stderr)
        manifest = {
            "name": name_fmt % tag,
            "version": tag,
            # This firmware does not speak Improv Wi-Fi. Declaring 0 makes
            # esp-web-tools skip its Improv probe after opening the port; the
            # default probe fails on a non-Improv device and leaves the serial
            # port closed, which breaks the dialog's built-in Logs & Console
            # ("Terminal disconnected: ... this.port.readable is null").
            "new_install_improv_wait_time": 0,
            "new_install_prompt_erase": True,
            "builds": [{"chipFamily": chip, "parts": parts}],
        }
        with open(os.path.join(man_dir, tag + ".json"), "w", encoding="utf-8") as f:
            json.dump(manifest, f, indent=2)
            f.write("\n")
        print("manifest: %s%s (%s, %d parts)" % (board + "/" if not legacy else "legacy/", tag, chip, len(parts)))

    have = sorted((f[:-5] for f in os.listdir(man_dir) if f.endswith(".json")),
                  key=version_key, reverse=True)
    with open(os.path.join(site, "versions.json"), "w", encoding="utf-8") as f:
        json.dump({"versions": have}, f, indent=2)
        f.write("\n")
    print("versions:", " ".join(have))


if __name__ == "__main__":
    main()
