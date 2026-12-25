# Releasing XZG (ESP-IDF)

Public releases are made in xyzroe/XZG (`main`). This repo (XZG_esp-idf, private) is the source; its Actions minutes are a
monthly budget: build and test locally (`tools/build_variant.sh`, `tools/test/*`, `tools/bridge/test/run.sh`), do not dispatch here.

## Pieces
| What | Where |
|---|---|
| Assets, manifest.json (schema 2), flash.json, legacy alias `XZG_<tag>.ota.bin` (= bridge) and its copies `00_XZG_...`, `01_XZG_...` for 20240914 and older | `tools/release/make_release.py`, `release.yml` job `release` |
| Publish as **Latest, non-prerelease** + post-publish check | `release.yml` steps *Publish release*, *Verify published release* |
| Web installer: orphan branch `installer` = snapshot of ALL stable releases (multi-part manifests from flash.json, `index.json` incl. legacy), rebuilt as one commit per release, fails above `vars.INSTALLER_LIMIT_MB` (800) packed | `tools/release/webinstall.py`, `release.yml` job `webinstall` |
| Legacy go-live: `releases:latest/xzg.json` (no `fs_sha`) and `20240914/manifest.json` -> tag / restore. Old versions up to 20240914 need no switch, they see a stable release at once ([OTA_UPDATE.md](docs/OTA_UPDATE.md), "Legacy channel") | `legacy_offer.yml`, `tools/release/legacy_offer.py`, `legacy_sim.py` |
| Announcement (Telegram, Discord), default = Latest, never nightly | `notify_release.yml`, `tools/release/notify_tag.sh` |

Rules: tags are `YYYYMMDD[.n]` and newer than `20261115` for the legacy `compareVersions` (`20261115.1` is NOT newer than
`20261115`: prefer a new date over `.n`). `nightly` is a prerelease, never Latest, never gets the alias or the legacy switch.
No release may contain `XZG_*.fs.bin` (legacy devices write it to LittleFS at boot). Commits made by workflows on `releases` and
`installer` are authored `vars.RELEASE_AUTHOR_NAME/EMAIL`, default `xyzroe <i@xyzroe.cc>`.

## First release runbook
0. Before merging #206: refresh it from this repo's `master` (contains the release PRs) and drop the obsolete
   `.github/workflows/cp_releases.yml` there (legacy backfill, replaced by `webinstall.py backfill`). After the merge:
   `git log origin/main` shows the release changes; `releases:latest/xzg.json` is still 20261115 (the restore constant in
   `legacy_offer.py` is that exact file).
1. Dry run (public repo, free): Actions -> `release` on `main`, `publish=none`, `scope=full`: all green; artifact `dist` has no
   `XZG_*.ota.bin` (nightly), manifest <= 8000 B. Locally: `python3 tools/test/webinstall_test.py` and `python3 tools/test/webinstall_workflow_test.py`.
2. Owner creates the tag on the merge commit: `git tag -a 20261228 -m "..." <sha> && git push origin 20261228`.
3. `release.yml` (tag -> full): publishes Latest, non-prerelease, incl. `XZG_<tag>.ota.bin`; *Verify published release* green;
   job `webinstall` rebuilds `installer` from all stable releases (one orphan commit; summary shows raw/packed size).
4. Verify read-only: `gh api repos/xyzroe/XZG/releases/latest -q .tag_name`;
   `curl -sfL https://github.com/xyzroe/XZG/releases/latest/download/manifest.json | jq .tag`;
   `curl -sI https://raw.githubusercontent.com/xyzroe/XZG/installer/<tag>/manifest-esp32-4mb.json` (200,
   `access-control-allow-origin: *`); `curl -s .../installer/index.json | jq '.releases[0].tag'`; the installer page lists
   the tag (after the wiki deploy). If the size guard ever fails: fallback = a small CORS proxy for release assets (not built).
5. Hardware, new firmware: a board on the new firmware finds the update itself and installs it.
6. Hardware, legacy -> bridge over the real GitHub (the path that can only be tested now): a legacy 20261115 test board (.87
   Olizig), legacy UI -> "GitHub releases" -> Install on the new tag (works before step 7, the alias exists). Expected: bridge
   downloads `latest/download/manifest.json` over https, migrates, new firmware with the settings.
7. Go live: Actions -> `legacy_offer`, `tag=<tag>`, `mode=offer`, `dry_run=true`, review the diff in the summary; again with
   `dry_run=false`. After ~5 min: `curl -s https://raw.githubusercontent.com/xyzroe/XZG/releases/latest/xzg.json`.
   Locally: `tools/release/legacy_sim.py --device-version 20261115 --commit f8fa7af` -> "update available <tag>", "fs: no download".
8. Every later stable release: run step 7 again (the bridge carries the tables of its own tag). Automatic switching from
   `release.yml` is a follow-up, not implemented.
9. Announcement (Telegram, Discord) is sent automatically after a stable release or promotion; own text: `.github/announcements/<tag>.md` (commit it before tagging). Manual resend: `notify_release` (tag empty = Latest).
10. Rollback: `legacy_offer`, `mode=restore` (legacy devices stop being offered the bridge). Never delete a published release
    (a bridge mid-migration needs its manifest).

## Release notes, prerelease and promotion

- Release title is the bare tag (`20261224`, no product prefix). The body is: downloads badge, the optional hand-written lead
  `.github/release-notes/<tag>.md`, translators, and a link to the workflow run with the flash/memory report (no size tables in the notes).
- A notes file containing the line `<!-- prerelease -->` makes `release.yml` publish the tag as a **prerelease, not Latest**: nobody is
  offered it (the bridge and the firmware OTA read `/releases/latest`), the web installer snapshot is skipped, and the verify step
  only checks that the assets download. Use it for a release that must be reviewed first.
- Promote: `gh release edit <tag> --prerelease=false --latest`; add the two bridge copies for old devices (section below, steps 1-3); then run workflow `installer` with that tag (rebuilds the `installer`
  branch) and `legacy_offer` (`mode=offer`, dry run first).
- Re-issuing a tag that has no users yet (bugs found): `gh release delete <tag> --cleanup-tag -y`, make sure `releases:latest/xzg.json`
  is the pre-switch one (`legacy_offer mode=restore`), move on to a new tag push on the fixed commit.

## Offering an existing release to 20240914 and older

For a release that was published without `00_XZG_<tag>.ota.bin` / `01_XZG_<tag>.ota.bin` (20261225, or a promoted prerelease). Only adds files; no
existing asset, `manifest.json` or `flash.json` changes, so updater, bridge and web installer are not affected. It is live at once.

1. Take the published bridge and check it against the manifest (in an empty directory):
   ```
   T=20261225; R=xyzroe/XZG; U=https://github.com/$R/releases/download/$T
   curl -sfLO $U/XZG_$T.ota.bin && curl -sfLO $U/manifest.json
   [ "$(shasum -a 256 < XZG_$T.ota.bin | cut -c1-64)" = "$(python3 -c 'import json;print(json.load(open("manifest.json"))["bridge"]["esp32"]["sha256"])')" ] && echo same
   ```
2. Only if it says `same`: `cp XZG_$T.ota.bin 00_XZG_$T.ota.bin; cp XZG_$T.ota.bin 01_XZG_$T.ota.bin; gh release upload $T 00_XZG_$T.ota.bin 01_XZG_$T.ota.bin -R $R`
   (no `--clobber`; with only one of the two there, nothing is offered).
3. Check: `tools/release/legacy_sim.py --api-list https://api.github.com/repos/$R/releases --device-version 20240914` -> "update available $T, .../01_XZG_$T.ota.bin".
4. For 20240926.x: workflow `legacy_offer`, `tag=$T`, `mode=offer`, `dry_run=true`: the diff may only add the `XZG-OTA` build to
   `20240914/manifest.json`; then `dry_run=false`.
5. Undo: `gh release delete-asset $T 00_XZG_$T.ota.bin -y -R $R`, the same for `01_`; `legacy_offer` `mode=restore` for the rest.

Before step 2 decide about single-core boards (ESP32-SOLO-1): 20240914 and older are the versions that run on them. The bridge of 20261225 refuses
such a chip and starts the old firmware again. With automatic installation on (off by default) the old firmware installs the bridge again
at the next boot, about every 5 minutes, and the gateway is offline most of the time. A release with `esp32-4mb-solo` does not refuse.
