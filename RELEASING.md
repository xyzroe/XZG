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
| Releases list for the web UI's all-releases window: orphan branch `releases-list` = `releases.json` (one force-pushed commit), after every tag release and on every `release` event (published/edited/deleted/...) | `releases_list.yml` (called by `release.yml` job `releases-list`), `tools/release/releases_list.py`, `releases_list_publish.sh` |
| Announcement (Telegram, Discord), default = Latest, never nightly | `notify_release.yml`, `tools/release/notify_tag.sh` |
| Nightly: every push to `main` -> orphan branch `nightly` (one force-pushed commit, release files of tag `nightly`), no release, no tag | `release.yml` step *Publish nightly*, `tools/release/nightly_branch.sh` |

Rules: tags are `YYYYMMDD[.n]` and newer than `20261115` for the legacy `compareVersions` (`20261115.1` is NOT newer than
`20261115`: prefer a new date over `.n`). `nightly` is never a GitHub release or tag (branch `nightly` only, section below), never gets the alias or the legacy switch.
No release may contain `XZG_*.fs.bin` (legacy devices write it to LittleFS at boot). Commits made by workflows on `releases`,
`installer`, `nightly` and `releases-list` are authored `vars.RELEASE_AUTHOR_NAME/EMAIL`, default `xyzroe <i@xyzroe.cc>`.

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
9. Announcement (Telegram, Discord) is sent automatically after a stable release or promotion; own text: `.github/announcements/<tag>.md`, picture: `<tag>.png`/`.jpg` next to it, sent first (commit both before tagging). Manual resend: `notify_release` (tag empty = Latest).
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

## Nightly builds (branch `nightly`)

Every merge into `main` (push; changes to docs, screenshots and Markdown only are skipped) runs the full `release` build and
`tools/release/nightly_branch.sh` replaces the orphan branch `nightly` with ONE commit: the files of `make_release.py --tag nightly`
and a `README.md` with the links. A newer merge cancels the running build. Manual refresh: dispatch `release` on `main` with `publish=nightly`.

- Permanent links, no login: `https://raw.githubusercontent.com/xyzroe/XZG/nightly/<file>`, list: <https://github.com/xyzroe/XZG/tree/nightly>.
- Files and names as in a release with `nightly` in place of the date: `xzg-<variant>-nightly.bin`, `-fs.bin`, `-full.bin`, `-boot.bin`,
  `-ptable.bin` (9 variants), `xzg-loader-<chip>-nightly.bin`, `xzg-certs-nightly.bin`, `xzg-bridge-esp32-nightly.bin`, `manifest.json`, `flash.json`.
  `manifest.json` and `flash.json` name the files without a path, they lie next to them. Not made for nightly: `XZG_<tag>.ota.bin`,
  `00_XZG_<tag>.ota.bin`, `01_XZG_<tag>.ota.bin` (copies of the bridge that only the legacy updater picks up; `make_release.py` refuses them
  for nightly because the legacy `compareVersions` cannot order "nightly"). An old Arduino XZG takes `xzg-bridge-esp32-nightly.bin` by upload.
- Why no release: old firmware 20240421 - 20240914 takes the first release of the GitHub list whatever it is, 20240504 - 20240603.1 would even
  report "nightly" as newer, and `legacy_offer` refuses while another release is on top. Branches are read by no firmware except `releases`
  and `zb_fws` (sources of all tags). `nightly_branch.sh` refuses when a tag `nightly` exists on the remote.
- Limits: GitHub refuses files of 100 MiB and more (the largest, a 16 MB `-full.bin`, is 16 MiB; the script checks). About 110 MB per
  commit; replaced commits become unreachable. `git clone --single-branch -b main` skips the branch.
- A device on a nightly: the update check compares commit times with the stable release (`/releases/latest`), so it reports "up to date"
  until a stable release from a newer commit exists, then offers it (and installs it with automatic installation). Its own release
  (`releases/download/nightly/`) does not exist: the loader/certs refresh is skipped silently, and a web filesystem left stale (app uploaded
  without its `-fs.bin`) cannot be fetched (error "FS: HTTP 404"): upload `xzg-<variant>-nightly-fs.bin` too, or flash with `flash.json`.
- Local check: `python3 tools/test/nightly_branch_test.py` (synthetic builds, local bare repository).

Core dumps: ELF files of every release and nightly build are kept as workflow artifacts, see [docs/COREDUMP.md](docs/COREDUMP.md).
