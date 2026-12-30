# Update & recovery

Updates come straight from GitHub releases of `xyzroe/XZG` (fixed, not configurable); no USB or own server needed.

- **ESP32 firmware** — over the air from the web UI, MQTT or the API; a local file goes through the loader.
- **Zigbee radio firmware** — updated by the gateway itself from the **UARTs** page ([Radio firmware](serial-zigbee.md#radio-firmware)).
- **Old (Arduino-based) XZG firmware** — cannot be updated directly; use the [migration bridge](migration.md).

## Update from GitHub

**Tools** page, System tab, **Firmware update** card. A badge on the Tools menu shows an available update.

![Tools page, Firmware update card](assets/images/wiki/tools-firmware-update-card.png)

| Row / button | Description |
|---|---|
| Board variant | Chip + installed partition table, e.g. `esp32-4mb`; only files of this variant are installed |
| **Install** | Enabled when an update is available; restarts into the loader, which downloads and starts it |
| **Releases and versions…** | Pick another or older release; pre-releases are tagged, releases without files for this board show "no firmware for this device" |

### How an update works

1. The device reads the release `manifest.json` and takes the entry of its board variant (none = refused). "Newer" means a later build timestamp.
2. The app **hands over to the loader** and restarts.
3. The loader downloads the app into the single app slot and checks size and SHA-256; an interrupted or bad download leaves nothing that starts. Then it starts the new app.
4. Loader errors appear on the card. The app marks itself valid after 30 s and becomes the **last good release** after 10 minutes of uptime.
5. If the web interface files are outdated, the app downloads the `-fs.bin` of the same release, checks its hash and writes it (at most 3 attempts per revision). Until then the card warns "Web interface files are outdated; they will be updated on the next start."
6. About 45 s after the network is up, the app also updates the **loader** and the **TLS certificates** from the same release when they differ (at most 3 loader writes per build). The `certs` partition holds the root certificates used for HTTPS downloads by both the app and the loader; it is not written by app or web file updates.

!!! note "One app slot only"
    The previous version is gone after an update. Recovery uses the [loader](#loader-and-recovery) and the last good release.

!!! note "When an update is refused"
    While another update runs, in flash mode, without a loader (installed from the release by itself about 45 s after the network is up), or with less than about 32 KB free heap (largest block >= 18 KB). Switch Bluetooth or other services off and retry.

### Scheduled check

**General** page, **Firmware update** card ([General](general.md#firmware-update)):

| Setting | Description | Default |
|---|---|---|
| Automatic update check | Check GitHub periodically | Off |
| New firmware check time | Time of day (HH:MM, local time) | 01:00 |
| Day of week | Every day, Mon … Sun | Every day |
| Install updates automatically | Install an available release right after the check | Off |

First check about 2 minutes after the network comes up, then at the set local time and day, once the clock is synchronised. A failed check is retried after 1 hour. Only the scheduled check auto-installs, and only with **Install updates automatically** on.

With Home Assistant, an update entity and an MQTT button "Check for updates" are also available (see [MQTT](mqtt.md)).

## GitHub mirror

Where GitHub is blocked or very slow (for example mainland China), set a mirror in **General -> Updates -> GitHub mirror**. The gateway, the loader and the web interface then reach GitHub through it; leave the field empty to use GitHub directly. Only GitHub hosts are rewritten (`github.com`, `api.github.com`, `codeload.github.com` and the `raw.`, `objects.`, `release-assets.`, `avatars.githubusercontent.com` hosts); links you click are not.

| **Prefix** switch | Field | Result for `https://github.com/xyzroe/XZG/...` |
|---|---|---|
| Off (replace domain) | `kkgithub.com` | `https://kkgithub.com/xyzroe/XZG/...` |
| On (prefix) | `gh-proxy.com` | `https://gh-proxy.com/https://github.com/xyzroe/XZG/...` |

- Replace domain: a domain only, no port, no `http://`.
- Prefix: `https://` + domain + optional path; a missing scheme is added and a trailing `/` is set. At most 79 characters.
- Through the mirror go: firmware updates (manifest, app, web files, loader, also when the loader installs them), radio firmware files, the device description library, the web interface language file, Bluetooth device pictures and the all-releases list.
- TLS stays on. A mirror whose certificate chain is not covered by the roots in the `certs` partition (Let's Encrypt, Sectigo, Google Trust Services) fails with "untrusted TLS certificate".
- A mirror can serve different files. The gateway checks size and SHA-256 against `manifest.json`, but that file also comes through the mirror, so this catches broken downloads, not a hostile mirror. Use a mirror only while GitHub is unreachable.

Details, public mirrors and running your own: [GITHUB_MIRROR.md](https://github.com/xyzroe/XZG/blob/main/docs/GITHUB_MIRROR.md).

## Update from a local file

Card **ESP32 update: local file** -> **Upload via loader** -> confirm. The device restarts into the loader and the browser opens its page; upload the app `.bin` or web files `-fs.bin` of your board variant.

API: `POST /app/boot?label=loader` with header `X-Confirm: loader`. The app's own `POST /update` accepts only a web files (LittleFS) image; an app image gets `409`.

## Loader and recovery

The **loader** is a small permanent firmware in its own partition. It installs the app and web files and takes over when the app does not start. Its web page is on the same address.

![Loader page: upload, last good release, start the app, Wi-Fi settings](assets/images/wiki/loader-page.png)

| Situation | What the loader does |
|---|---|
| No command, app and web files complete | Starts the app |
| Update from GitHub | Downloads, checks and installs, then starts the app. A failed download is retried 3 times (after 5 and 30 s); if the old app is still complete it starts and reports the error |
| **Upload via loader** | Shows its page and waits 10 minutes for an upload, then starts the old app if it is still complete |
| App or web files missing | Shows its page |
| New app crashed before it confirmed itself | Installs the last good release, once |
| App crashes 5 times without 10 minutes of uptime in between | The app hands over to the loader, which installs the last good release, once. If there is none, or it is the crashing build, the page opens, names the last good build and asks for its file |

The loader page can upload an app or `-fs.bin`, install the last good or newest release, start the app anyway, and set Wi-Fi. If it gets no network address within 60 s it opens an access point `XZG-LOADER-XXXX` (http://192.168.4.1).

!!! tip "Keep your `.bin` files"
    After a crash loop the loader can reinstall only a **release** by itself; builds you flashed or uploaded are not kept on the device, so keep your `.bin` files.

A loader command applies to one start only: after a reset, power cycle or USB flash a complete app starts normally, so a lost loader page never locks you out.

## USB recovery

If the device does not start at all, flash it over USB: [Install](install.md#flashing-a-device-over-usb) (clean `-full.bin`, or `flash.json` to keep settings).
