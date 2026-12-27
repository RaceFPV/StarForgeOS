#!/usr/bin/env python3
"""Write the esp-web-tools manifests for the flash site.

    make_manifest.py <site_dir> <tag> [<tag> ...]

Each tag must already have its four bins at <site_dir>/firmware/<tag>/.
Writes manifests/<tag>.json and versions.json (newest first). Run on every
release deploy; it is idempotent and keeps the tags that are already there.
"""
import json
import os
import re
import sys

# The esp32-s3-touch layout: bootloader at 0x0 (S3, not the C5's 0x2000).
PARTS = [
    ("bootloader.bin", 0x0),
    ("partitions.bin", 0x8000),
    ("firmware.bin", 0x10000),
    ("spiffs.bin", 0x290000),
]


def version_key(tag):
    """v4.0.0-alpha.1 < v4.0.0 < v4.1.0; non-semver tags sort last."""
    m = re.match(r"^v?(\d+)\.(\d+)\.(\d+)(?:-(alpha|beta|rc)\.?(\d+))?$", tag)
    if not m:
        return (0, 0, 0, 0, 0, tag)
    major, minor, patch = int(m.group(1)), int(m.group(2)), int(m.group(3))
    pre = {"alpha": 1, "beta": 2, "rc": 3, None: 4}[m.group(4)]
    pre_n = int(m.group(5) or 0)
    return (major, minor, patch, pre, pre_n, "")


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    site, tags = sys.argv[1], sys.argv[2:]
    man_dir = os.path.join(site, "manifests")
    os.makedirs(man_dir, exist_ok=True)

    for tag in tags:
        fw = os.path.join(site, "firmware", tag)
        parts = []
        for name, offset in PARTS:
            if os.path.exists(os.path.join(fw, name)):
                # esp-web-tools resolves a part's path with new URL(path,
                # <manifest URL>), i.e. relative to manifests/<tag>.json ->
                # this must climb back out of manifests/ or the browser asks
                # for /manifests/firmware/... and gets 403 from the bucket.
                parts.append({"path": "../firmware/%s/%s" % (tag, name), "offset": offset})
            else:
                print("warning: %s missing for %s" % (name, tag), file=sys.stderr)
        manifest = {
            "name": "StarForgeOS %s" % tag,
            "version": tag,
            "new_install_prompt_erase": True,
            "builds": [{"chipFamily": "ESP32-S3", "parts": parts}],
        }
        with open(os.path.join(man_dir, tag + ".json"), "w", encoding="utf-8") as f:
            json.dump(manifest, f, indent=2)
            f.write("\n")
        print("manifest: %s (%d parts)" % (tag, len(parts)))

    have = sorted((f[:-5] for f in os.listdir(man_dir) if f.endswith(".json")),
                  key=version_key, reverse=True)
    with open(os.path.join(site, "versions.json"), "w", encoding="utf-8") as f:
        json.dump({"versions": have}, f, indent=2)
        f.write("\n")
    print("versions:", " ".join(have))


if __name__ == "__main__":
    main()
