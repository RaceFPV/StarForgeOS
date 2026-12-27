#!/usr/bin/env python3
"""Write the esp-web-tools manifests for the flash site.

    make_manifest.py [--legacy] <site_dir> <tag> [<tag> ...]

Each tag must already have its bins at <site_dir>/firmware/<tag>/.
Writes manifests/<tag>.json and versions.json (newest first).

Two firmware families share the page (one call per family):

  default   StarForgeOS host - Waveshare ESP32-S3-Touch-LCD-2: ESP32-S3,
            bootloader 0x0, partitions 0x8000, app 0x10000, spiffs 0x290000
  --legacy  starforge-legacy - ESP32-C5 receiver firmware for the Seeed XIAO
            ESP32-C5 daughterboard: ESP32-C5, bootloader 0x2000, partitions
            0x8000, app 0x10000 (the C5 has no spiffs image)

Run on every release deploy; it is idempotent and keeps the tags that are
already there.
"""
import json
import os
import re
import sys

# (file, offset) per family. The C5's bootloader lives at 0x2000, the S3's at 0x0.
FAMILIES = {
    "host": {
        "name": "StarForgeOS %s",
        "chip": "ESP32-S3",
        "parts": [
            ("bootloader.bin", 0x0),
            ("partitions.bin", 0x8000),
            ("firmware.bin", 0x10000),
            ("spiffs.bin", 0x290000),
        ],
    },
    "legacy": {
        "name": "StarForge Legacy %s",
        "chip": "ESP32-C5",
        "parts": [
            ("bootloader.bin", 0x2000),
            ("partitions.bin", 0x8000),
            ("firmware.bin", 0x10000),
        ],
    },
}


def version_key(tag):
    """v4.0.0-alpha.2 < v4.0.0 < v4.1.0; non-semver tags sort last."""
    m = re.match(r"^v?(\d+)\.(\d+)\.(\d+)(?:-(alpha|beta|rc)\.?(\d+))?$", tag)
    if not m:
        return (0, 0, 0, 0, 0, tag)
    major, minor, patch = int(m.group(1)), int(m.group(2)), int(m.group(3))
    pre = {"alpha": 1, "beta": 2, "rc": 3, None: 4}[m.group(4)]
    pre_n = int(m.group(5) or 0)
    return (major, minor, patch, pre, pre_n, "")


def main():
    args = sys.argv[1:]
    family = "host"
    if args and args[0] == "--legacy":
        family = "legacy"
        args = args[1:]
    if len(args) < 2:
        sys.exit(__doc__)
    spec = FAMILIES[family]
    site, tags = args[0], args[1:]
    man_dir = os.path.join(site, "manifests")
    os.makedirs(man_dir, exist_ok=True)

    for tag in tags:
        fw = os.path.join(site, "firmware", tag)
        parts = []
        for name, offset in spec["parts"]:
            if os.path.exists(os.path.join(fw, name)):
                # esp-web-tools resolves a part's path with new URL(path,
                # <manifest URL>), i.e. relative to manifests/<tag>.json ->
                # this must climb back out of manifests/ or the browser asks
                # for /manifests/firmware/... and gets 403 from the bucket.
                parts.append({"path": "../firmware/%s/%s" % (tag, name), "offset": offset})
            else:
                print("warning: %s missing for %s" % (name, tag), file=sys.stderr)
        manifest = {
            "name": spec["name"] % tag,
            "version": tag,
            # This firmware does not speak Improv Wi-Fi. Declaring 0 makes
            # esp-web-tools skip its Improv probe after opening the port; the
            # default probe fails on a non-Improv device and leaves the serial
            # port closed, which breaks the dialog's built-in Logs & Console
            # ("Terminal disconnected: ... this.port.readable is null").
            "new_install_improv_wait_time": 0,
            "new_install_prompt_erase": True,
            "builds": [{"chipFamily": spec["chip"], "parts": parts}],
        }
        with open(os.path.join(man_dir, tag + ".json"), "w", encoding="utf-8") as f:
            json.dump(manifest, f, indent=2)
            f.write("\n")
        print("manifest: %s (%s, %d parts)" % (tag, spec["chip"], len(parts)))

    have = sorted((f[:-5] for f in os.listdir(man_dir) if f.endswith(".json")),
                  key=version_key, reverse=True)
    with open(os.path.join(site, "versions.json"), "w", encoding="utf-8") as f:
        json.dump({"versions": have}, f, indent=2)
        f.write("\n")
    print("versions:", " ".join(have))


if __name__ == "__main__":
    main()
