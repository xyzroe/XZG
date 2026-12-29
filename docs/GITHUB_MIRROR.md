# GitHub mirror

Where GitHub is blocked or very slow (mainland China above all), the gateway, its loader and its web UI can reach GitHub
through a **host-replacement mirror**. Setting: **General → Updates → GitHub mirror** (`ghMirror` of the system config,
empty = GitHub directly).

## Format: one domain, the GitHub hosts are replaced

The value is a domain, e.g. `kkgithub.com`. Every URL on a GitHub host keeps its path and query; only the host is replaced:

| GitHub host | becomes (mirror `D`) |
|---|---|
| `github.com` | `D` |
| `api.github.com`, `codeload.github.com` | `api.D`, `codeload.D` |
| `raw.githubusercontent.com`, `objects.githubusercontent.com`, `release-assets.githubusercontent.com`, `avatars.githubusercontent.com` | `raw.D`, `objects.D`, `release-assets.D`, `avatars.D` |

```
ghMirror = kkgithub.com
https://github.com/xyzroe/XZG/releases/latest/download/manifest.json -> https://kkgithub.com/xyzroe/XZG/releases/latest/download/manifest.json
https://raw.githubusercontent.com/xyzroe/xzg_zigbee_coordinator/ddb  -> https://raw.kkgithub.com/xyzroe/xzg_zigbee_coordinator/ddb
```

This is the naming of the host-replacement mirrors used in China (`kkgithub.com`, `bgithub.xyz` and similar: the user
types `kkgithub.com` instead of `github.com`, `raw.kkgithub.com` instead of `raw.githubusercontent.com`). One field is
enough because the subdomains follow the same rule. `gist.github.com`, `*.github.io` and other hosts are not rewritten.

Rules (the firmware checks them, `main/ghmirror.h`; the page sends what the user typed):

- a domain only: lowercase letters, digits, `-`, `.`, at least one dot, at most 63 characters;
- what users paste is cleaned: `https://KKGitHub.com/` is stored as `kkgithub.com`;
- no path, port or IP prefix-proxies: those (`https://ghproxy.example/https://github.com/...`) are a different scheme and
  are not supported.

TLS stays on: every mirror host needs a certificate from a public CA (the ESP-IDF bundle; the loader has its own roots in
the `certs` partition: ISRG Root X1/X2 = Let's Encrypt and USERTrust ECC = Sectigo, which covers the usual mirrors;
a mirror with another CA works for the app but not for the loader). Plain `http://` is never used.

**Redirects.** A GitHub release download is a redirect to `release-assets.githubusercontent.com`. The gateway and the loader
move a redirect target on a GitHub host to the mirror host as well (`ghm_redirect`), so the mirror may pass GitHub's
`Location` on unchanged, but it must then serve `release-assets.D` too.

## What goes through the mirror

| Download | Who | How |
|---|---|---|
| Firmware update: `manifest.json`, app, web FS, loader image | gateway (`fwupdate.c` `http_get`) | URL and every redirect mapped |
| The same files installed by the loader (update hand-off, recovery, "last good release") | loader (`tools/bridge/main/http_open.c`) | the app writes the domain to NVS `ldr/ghm` at boot and on save; the loader maps URL and redirects |
| Device description library (`raw.githubusercontent.com/xyzroe/xzg_zigbee_coordinator/ddb`) | gateway (`zigbee_glue.c`) | URL handed to the coordinator component, applied live after saving |
| Radio firmware files (HTTPS job) | gateway (`radio_flash.c`) | URL and redirects mapped |
| Radio firmware lists and files checked in the browser (`XZG-MT/fw_files/...`), old `zb_fws` list and notes | browser (`radiofw.js`, `functions.js` `ghUrl`) | needs CORS on `raw.D` |
| All-releases window (`api.github.com/repos/xyzroe/XZG/releases`) | browser | needs `api.D`; most public mirrors do not serve the API: then the window shows the error, the update itself works |

Stored URLs stay GitHub URLs (loader command, `last_url`), so clearing the mirror later needs nothing else.

Not routed: plain links the user clicks (issues, docs, About page, `@user`/`#123` in release notes), non-GitHub hosts
(zigbee2mqtt.io pictures, `mindy.cc`), build-time downloads (components in `main/idf_component.yml`, ESP-IDF, CI), the
one-time migration **bridge** (it runs from legacy firmware that has no mirror setting) and the web installer pages.
Full list: `screens/gh-mirror-2026-12-29/LINKS.md` in the working tree (not committed) and the PR description.

## Public mirrors (checked 2026-12-29 from Germany)

Host-replacement mirrors are run by private people, come and go, and often answer only to Chinese IPs (403/404 abroad),
so none is built in:

- `kkgithub.com`: the best known one (`raw.`, `api.`, ... subdomains); from Europe all hosts answered 404/were unreachable.
- `bgithub.xyz`: `raw.bgithub.xyz` served files; `bgithub.xyz` and `api.` answered 403 abroad.
- jsDelivr (`cdn.jsdelivr.net/gh/<owner>/<repo>@<branch>/<path>`) works world-wide and in China for raw files, but its URL
  scheme is not a host replacement and it has no release assets: not usable for updates.
- prefix proxies (`ghproxy.net`, `gh-proxy.com`, `ghfast.top`, ...) are popular, but are a different URL scheme.

## Trust

A mirror sees and serves everything listed above, so it can serve **different files**. The gateway checks size and
SHA-256 of every release file against `manifest.json`, but that file comes through the mirror too: this catches broken
downloads, not a hostile mirror. Releases are not signed and Secure Boot is not used. Radio firmware: format and CRC
checks only. Device library: JSON descriptions only. Use a mirror you trust (ideally your own) and clear the setting when
GitHub is reachable again.

## Running your own mirror

A server with a wildcard certificate for `D` and `*.D` (Let's Encrypt DNS-01) that proxies `D` to `github.com` and `X.D`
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

Keep it limited to these hosts. `tools/web/devserver.mjs` mocks the setting (`XZG_GH_MIRROR=kkgithub.com` with a
`mock-*` device).

## Device library URL

The library URL is no longer a setting: earlier firmware stored `zbLibUrl` (`zbCfg` in NVS and backups); it is now
ignored and the library is always `https://raw.githubusercontent.com/xyzroe/xzg_zigbee_coordinator/ddb` (the URL flashed
gateways already use), through the mirror when one is set. A custom value is reported once in the log. The repository and
the `ddb` branch stay where they are.
