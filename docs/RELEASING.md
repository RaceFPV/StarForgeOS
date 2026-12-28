# Releasing StarForgeOS

## Version

The version lives in two files and both ship:

- `src/config/config.h` — `SF_FW_VERSION` (what `/api/status` and the export report)
- `README.md` — the "version x.y.z" line in the opening paragraph

Bump both in the same commit. A minor bump for a capability, a patch for a fix.
The release tag is `v<x.y.z>` (annotated).

## Flow

1. `pio test -e native` — host suite, under a second.
2. `tools/build_all_envs.sh` — all twenty PlatformIO environments.
3. Commit, push `main` (or the maintenance branch), and wait for **Multi-Board
   Tests** and **Native Tests** to pass. That is the on-device gate.
4. `git tag -a v<x.y.z> -F tagmsg.txt` → `git push origin v<x.y.z>`.
5. `gh release create v<x.y.z> --title "..." --notes-file notes.md`.
   Publishing the release is what builds the artifacts: `build.yml` (one zip per
   board + `ota.json`). Check the asset list and `strings` a shipped
   `firmware.bin` for the new version.
6. Publish the browser flasher from a `starforge-ota` checkout — **a release
   tag is not finished until the flasher serves it**:
   `./infra/scripts/deploy-flash-site.sh` — it takes the newest published
   release carrying `StarForge-esp32-s3-touch.zip` and uploads the site to
   https://starforge.racefpv.io/ (CloudFront + S3). Confirm
   `https://starforge.racefpv.io/versions.json` lists the new tag.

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
  (`Multi-Board Tests`, `Native Tests`, `Build Validation`); the release build
  needs nothing extra.

`git checkout v3.2.0` (or the `release/3.2` branch head) is what an RX5808 user
is told to stay on.
