# GitHub mirror

Where GitHub is blocked or very slow (mainland China above all), the gateway, its loader and its web UI can reach GitHub
through a mirror. Setting: **General → Updates → GitHub mirror** (`ghMirror` of the system config, empty = GitHub
directly) with the switch **Prefix**. One rule (`ghm_url` in `main/ghmirror.h`, `ghUrl` in `websrc/js/functions.js`) is used
by the gateway, the loader and the browser; only these GitHub hosts are rewritten: `github.com`, `api.github.com`,
`codeload.github.com`, `raw.` / `objects.` / `release-assets.` / `avatars.githubusercontent.com` (not `gist.github.com`,
`*.github.io` or look-alikes).

## Two styles

| Switch | Field | Stored | `https://github.com/xyzroe/XZG/releases/latest/download/manifest.json` becomes |
|---|---|---|---|
| off: **replace domain** | `kkgithub.com` | `kkgithub.com` | `https://kkgithub.com/xyzroe/XZG/releases/latest/download/manifest.json` |
| on: **prefix** | `gh-proxy.com` | `https://gh-proxy.com/` | `https://gh-proxy.com/https://github.com/xyzroe/XZG/releases/latest/download/manifest.json` |

The stored value tells the style itself (a prefix starts with `https://`), so the loader gets the same one string
(NVS `ldr/ghm`) and needs no extra key.

**Replace domain** (host-replacement mirrors `kkgithub.com`, `bgithub.xyz`, ...): path and query stay, the host is replaced:

| GitHub host | becomes (mirror `D`) |
|---|---|
| `github.com` | `D` |
| `api.github.com`, `codeload.github.com` | `api.D`, `codeload.D` |
| `raw.githubusercontent.com`, `objects.githubusercontent.com`, `release-assets.githubusercontent.com`, `avatars.githubusercontent.com` | `raw.D`, `objects.D`, `release-assets.D`, `avatars.D` |

**Prefix** (proxies `gh-proxy.com`, `ghproxy.net`, ...): the mirror address is put in front of the whole GitHub URL. The
address may have a path (`https://example.org/gh/`).

Rules (the firmware checks them, `main/ghmirror.h`; the page sends what the user typed plus the switch):

- replace: a domain only: lowercase letters, digits, `-`, `.`, at least one dot; `https://KKGitHub.com/` is stored as `kkgithub.com`;
- prefix: `https://` + such a domain + an optional path (`A-Z a-z 0-9 - . _ ~ /`); `gh-proxy.com` and `HTTPS://Gh-Proxy.com`
  are stored as `https://gh-proxy.com/` (scheme added, host lowercased, one trailing `/`);
- both: at most 79 characters, no port, no `http://` (refused).

TLS stays on, and the app and the loader trust the same roots: those in the `certs` partition (no roots are built into
either image; `main/tls_roots.c`, `tools/bridge/main/certs.c`). They are ISRG Root X1/X2 = Let's Encrypt, USERTrust ECC =
Sectigo, GTS Root R1/R4 = Google Trust Services (gh-proxy.com, Cloudflare), which covers GitHub and the usual mirrors.
Plain `http://` is never used.

**A mirror with another CA** (DigiCert, ZeroSSL RSA, Amazon, a private CA ...) fails in the app *and* in the loader with
"untrusted TLS certificate (its root CA is not in the certs partition)" (update card, radio firmware dialog, log). Check a
host before using it: `openssl s_client -connect HOST:443 -servername HOST -CAfile tools/bridge/certs/loader_roots.pem`
must end in `Verify return code: 0 (ok)`. Ways out: a mirror from the list above; or put the extra root into the
partition (`tools/bridge/mkcerts.py roots.pem certs.bin <seq>` with `seq` above the current one, flash `certs.bin` at the
`certs` offset, or send the PEM to the loader `POST /certs`); the next release certs replace it again (higher `seq`),
so a root that is needed for good belongs in `loader_roots.pem` (8 KB per copy, about 1.7 KB still free).

**Redirects.** A GitHub release download is a redirect to `release-assets.githubusercontent.com`. After every redirect the
gateway and the loader apply the same rule to the new `Location` (`ghm_redirect`): a target on a GitHub host goes through
the mirror as well (replace: `release-assets.D`; prefix: `<prefix>https://release-assets...`), a target the mirror already
rewrote (`https://gh-proxy.com/https://release-assets...`, or the relative `/https://github.com/...` of ghproxy.net, which
ESP-IDF resolves against the mirror host) is not a GitHub host and stays as it is.

## What goes through the mirror

| Download | Who | How |
|---|---|---|
| Firmware update: `manifest.json`, app, web FS, loader image | gateway (`fwupdate.c` `http_get`) | URL and every redirect mapped |
| The same files installed by the loader (update hand-off, recovery, "last good release") | loader (`tools/bridge/main/http_open.c`) | the app writes the value to NVS `ldr/ghm` at boot and on save; the loader maps URL and redirects |
| Device description library (`raw.githubusercontent.com/xyzroe/xzg_zigbee_coordinator/ddb`) | gateway (`zigbee_glue.c`) | URL handed to the coordinator component, applied live after saving |
| Radio firmware files (HTTPS job) | gateway (`radio_flash.c`) | URL and redirects mapped |
| Radio firmware lists and files checked in the browser (`XZG-MT/fw_files/...`), old `zb_fws` list and notes | browser (`radiofw.js`, `functions.js` `ghUrl`) | needs CORS on `raw.D` |
| Device pictures on the Bluetooth cards (`xzg_ble_component`, `images` branch) | browser (`ble.js`, `ghUrl`) | needs `raw.D` |
| Web UI translations other than English (`raw.githubusercontent.com/xyzroe/XZG/<build commit>/websrc/json/<lang>.json`, [I18N.md](I18N.md)) | browser (`functions.js` `i18nLoad`, `ghUrl`) | needs CORS on `raw.D`; the mirror value is remembered in the browser so the login page uses it too; on an error English is shown with a short notice |
| All-releases window (`raw.githubusercontent.com/xyzroe/XZG/releases-list/releases.json`) | browser (`functions.js` `fetchReleaseData`) | needs CORS on `raw.D` (no `api.github.com`); on an error the window shows it with a link to the releases page, the update itself works |

Stored URLs stay GitHub URLs (loader command, `last_url`), so clearing the mirror later needs nothing else.

Not routed: plain links the user clicks (issues, docs, About page, `@user`/`#123` in release notes), non-GitHub hosts
(zigbee2mqtt.io pictures, `mindy.cc`), build-time downloads (components in `main/idf_component.yml`, ESP-IDF, CI), the
one-time migration **bridge** (it runs from legacy firmware that has no mirror setting) and the web installer pages.
Full list: `screens/gh-mirror-2026-12-29/LINKS.md` in the working tree (not committed) and the PR description.

## Public mirrors (checked 2026-12-29 from Germany, plain requests without any credentials)

None is built into the firmware: these are run by private people, come and go, and some answer only inside China.

Prefix proxies, `curl` with the real gateway URLs (release `20261228`):

| | `gh-proxy.com` | `ghproxy.net` | `ghfast.top` |
|---|---|---|---|
| Release `latest/download/manifest.json` | 302 to `https://gh-proxy.com/https://release-assets...` (already prefixed), then 200, correct file | 302 to the relative `/https://github.com/.../download/20261228/manifest.json`, then 200, correct file | no DNS answer (1.1.1.1, 8.8.8.8) |
| Release asset `xzg-esp32-4mb-20261228.bin` (1.9 MB) | 200 without redirect (the proxy follows it), SHA-256 matches, 0.5 s | 200 without redirect, SHA-256 matches, 2.3 s | - |
| raw (`xzg_zigbee_coordinator/ddb/index.json`, `XZG-MT/fw_files/ti/manifest.json`) | 200 | 200 | - |
| `api.github.com/repos/xyzroe/XZG/releases` (no longer used: the releases list is on raw) | 200 (JSON) | 403 ("only github.com releases / archive / ...") | - |
| TLS chain (`certs` roots: ISRG, USERTrust ECC, GTS R1/R4) | Google Trust Services (GTS Root R4): app and loader (GTS roots in `certs` since this release; with older certs neither, see below) | Let's Encrypt (ISRG): app and loader | - |
| CORS `Access-Control-Allow-Origin: *` (browser fetches) | yes, also on the redirect | yes on 200, not on the 302 (the browser does not fetch release downloads) | - |

So with `gh-proxy.com` everything works once the device has the certs of this release (Cloudflare may switch the CA);
with `ghproxy.net` everything works but the all-releases window. A device that still has older certs (no GTS roots) cannot
reach `gh-proxy.com` at all, app or loader: take GitHub directly or `ghproxy.net` (Let's Encrypt) for that one update. The
app then writes the new certs itself (45 s after start, `fwupdate.c` certs update) and uses them at once.

Replace-domain mirrors:

- `kkgithub.com`: the best known one (`raw.`, `api.`, ... subdomains); from Europe all hosts answered 404/were unreachable.
- `bgithub.xyz`: `raw.bgithub.xyz` served files; `bgithub.xyz` and `api.` answered 403 abroad.
- jsDelivr (`cdn.jsdelivr.net/gh/<owner>/<repo>@<branch>/<path>`) works world-wide and in China for raw files, but its URL
  scheme is neither style and it has no release assets: not usable for updates.

## Trust

A mirror sees and serves everything listed above, so it can serve **different files**. The gateway checks size and
SHA-256 of every release file against `manifest.json`, but that file comes through the mirror too: this catches broken
downloads, not a hostile mirror. Releases are not signed and Secure Boot is not used. Radio firmware: format and CRC
checks only. Device library: JSON descriptions only. Translations: only plain strings whose HTML tags equal the English text are used. Use a mirror you trust (ideally your own) and clear the setting when
GitHub is reachable again.

## Running your own mirror

Replace style: a server with a wildcard certificate for `D` and `*.D` (Let's Encrypt DNS-01) that proxies `D` to `github.com` and `X.D`
to `X.github.com` / `X.githubusercontent.com`, nginx sketch:

```nginx
map $host $gh { ~^(api|codeload)\.  $1.github.com; ~^(raw|objects|release-assets|avatars)\.  $1.githubusercontent.com; default github.com; }
server {
    listen 443 ssl; server_name gh.example.org *.gh.example.org;      # ghMirror = gh.example.org
    resolver 1.1.1.1;
    location / { proxy_pass https://$gh; proxy_set_header Host $gh; proxy_ssl_server_name on;
                 add_header Access-Control-Allow-Origin * always; }
}
```

Prefix style needs no wildcard certificate: any proxy that answers `https://P/https://github.com/...` (for example the open
source gh-proxy) works. Keep it limited to the GitHub hosts. `tools/web/devserver.mjs` mocks the setting
(`XZG_GH_MIRROR=kkgithub.com` or `XZG_GH_MIRROR=https://gh-proxy.com/` with a `mock-*` device).

## Device library URL

The library URL is no longer a setting: earlier firmware stored `zbLibUrl` (`zbCfg` in NVS and backups); it is now
ignored and the library is always `https://raw.githubusercontent.com/xyzroe/xzg_zigbee_coordinator/ddb` (the URL flashed
gateways already use), through the mirror when one is set. A custom value is reported once in the log. The repository and
the `ddb` branch stay where they are.

## Releases list without api.github.com

The all-releases window reads `releases.json` from the data branch `releases-list` of xyzroe/XZG
(`https://raw.githubusercontent.com/xyzroe/XZG/releases-list/releases.json`, through the mirror like every other raw file).
Format: `{"v":1,"releases":[{"tag","date","pre","body","assets":[names]}]}`, newest first, drafts left out, at most 60.
`tools/release/releases_list.py` builds it from the GitHub API, `tools/release/releases_list_publish.sh` force-pushes it as the
only commit of that branch (no push when nothing changed; main, tags and release assets are never touched). Workflow
`releases_list.yml` runs both after every tag release (called from `release.yml`) and on the `release` events
`published`, `edited` (changed notes), `deleted`, `unpublished`, `prereleased`, `released`. Test: `tools/test/releases_list_test.py`,
the UI side in `tools/test/md_render_test.mjs`.
