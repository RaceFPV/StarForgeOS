# Releasing StarForgeOS

## Version

The version ships in two places, and two flash-site docs quote the current tag:

- `src/config/config.h` — `SF_FW_VERSION` (what `/api/status` and the export report)
- `README.md` — the "version x.y.z" line in the opening paragraph
- `flash_web/make_manifest.py` (the semver docstring example) and
  `flash_web/README.md` (the deploy example line)

Bump all four in the same commit, and re-record the LCD simulator goldens with
it (the header strip draws the version on every screen):
`LCDSIM_UPDATE_GOLDENS=1 tools/lcd_sim/build/lcdsim tools/lcd_sim/scripts/goldens.txt`.
A minor bump for a capability, a patch for a fix. The release tag is `v<x.y.z>`
(annotated); 4.x pre-releases are `v4.0.0-alpha.N` and are published with
`--prerelease`.

## Flow

1. `pio test -e native` — host suite, under a second (119 cases).
2. `tools/build_all_envs.sh` — every firmware environment in `platformio.ini`
   (7 in 4.x).
3. Commit, push `main` (or the maintenance branch), and wait for **Native Tests**
   and **StarForgeOS Build** to pass (both run on `main`, `develop` and
   `release/*`). That is the automated gate.
4. `git tag -a v<x.y.z> -F tagmsg.txt` → `git push origin v<x.y.z>`.
5. `gh release create v<x.y.z> --title "..." --notes-file notes.md` (add
   `--prerelease` for an alpha). Publishing the release triggers **Build
   PlatformIO Firmware** (`build.yml`), which builds one `StarForge-<env>.zip`
   per host board (bootloader, partitions, firmware, spiffs). Check the asset
   list and `strings` a shipped `firmware.bin` for the new version.
6. The browser flasher follows automatically: when the release build finishes
   (all seven zips attached), `build.yml`'s `notify-flash-site` job dispatches
   `deploy-flash-site.yml` in `starforge-ota`, which publishes
   https://starforge.racefpv.io/ (CloudFront + S3) and invalidates it.
   Confirm `https://starforge.racefpv.io/versions.json` lists the new tag —
   **a release tag is not finished until the flasher serves it**. If the
   dispatch did not fire, or the flasher page changed without a release, run
   `./infra/scripts/deploy-flash-site.sh` from a `starforge-ota` checkout or
   `gh workflow run deploy-flash-site.yml -R RaceFPV/starforge-ota`.

## Maintenance branches

- **`release/3.2`** — the frozen RX5808 / NovaCore line, cut at **v3.2.0**.
  v3.2.0 is the last release that supports an RX5808 receiver; `main` moves on
  to 4.0.0 (C5 daughterboard only).
- Security and bug fixes for RX5808/NovaCore users are cherry-picked onto
  `release/3.2`, never merged from `main` (which is C5-only after 4.0.0).
- A 3.2.x security release: bump `SF_FW_VERSION` (and the README line) to
  `3.2.<n>` on `release/3.2`, run `pio test -e native` + the build gate, push,
  tag `v3.2.<n>`, `gh release create`. `build.yml` triggers on any published
  release, whatever branch it came from.
- Pushes and pull requests on `release/*` run the same gates as `main`
  (**Native Tests**, **StarForgeOS Build**); the release build needs nothing
  extra.

`git checkout v3.2.0` (or the `release/3.2` branch head) is what an RX5808 user
is told to stay on.
