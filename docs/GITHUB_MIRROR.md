# GitHub mirror

Where GitHub is blocked or very slow, the gateway and its web UI can reach GitHub through a **prefix proxy**.
Setting: **General → Updates → GitHub mirror** (`ghMirror` of the system config, empty = GitHub directly).

## Format

The value is a prefix that is put in front of the full GitHub URL:

```
ghMirror = https://ghproxy.example/
https://github.com/xyzroe/XZG/releases/latest/download/manifest.json
  -> https://ghproxy.example/https://github.com/xyzroe/XZG/releases/latest/download/manifest.json
```

This is the format of the common open-source GitHub proxies ([hunshcn/gh-proxy](https://github.com/hunshcn/gh-proxy)
and its many public instances and forks): they take `<proxy>/<original URL>`, so one value covers every GitHub host and
no URL mapping per host is needed. A host replacement (`github.com` → `mirror.example`) was not chosen: it needs one
mirror name per GitHub host (release downloads, raw files, API, CDN) and few proxies work that way.

Rules (checked by the page and again by the firmware, `main/ghmirror.h`):

- `https://` only, `https://host/` or `https://host/path/`; a missing final `/` is added;
- at most 63 characters (the prefix plus the device library URL must fit the coordinator's 127-character URL);
- no spaces, quotes, `?`, `#` and similar characters.

TLS stays on: the proxy needs a certificate the gateway trusts (the ESP-IDF certificate bundle, i.e. public CAs).
Plain `http://` and self-signed certificates are refused.

Rewritten are URLs on `github.com`, `raw.githubusercontent.com`, `objects.githubusercontent.com`,
`release-assets.githubusercontent.com`, `codeload.github.com` and `api.github.com`; anything else is used unchanged,
and a URL that already starts with the prefix is not prefixed twice.

## What goes through the mirror

| Download | Who | Notes |
|---|---|---|
| Firmware update: `manifest.json`, app, web FS, loader (`releases/latest/download/...`, `releases/download/<tag>/...`) | gateway (`fwupdate.c`) | the loader gets the mirrored URL too, also for its recovery download |
| Device description library (`raw.githubusercontent.com/xyzroe/xzg_zigbee_coordinator/ddb`) | gateway (`zigbee_glue.c`) | applied live after saving the General page |
| Radio firmware files picked in the web UI | gateway (`radio_flash.c`) | the web sends the GitHub URL, the gateway prefixes it |
| Radio firmware lists (`XZG-MT/fw_files/<family>/manifest.json`, old `zb_fws` list and notes) | browser (`radiofw.js`, `functions.js`) | the proxy must send `Access-Control-Allow-Origin` (gh-proxy does) |
| All-releases window (`api.github.com/repos/xyzroe/XZG/releases`) | browser | **many proxies do not serve `api.github.com`** (gh-proxy does not): then the window shows the error, the update itself still works |

Not routed (on purpose or not possible):

- plain links the user clicks (issues, docs, `about` page, Zigbee interface docs, `@user`/`#123` in release notes): the
  browser opens them normally;
- download-count badges in the release notes (`img.shields.io`) and the device list `mindy.cc/dev_list.json`: not GitHub;
- build-time dependencies (`main/idf_component.yml` components, ESP-IDF): fetched by the build machine, not the gateway;
- redirects: the gateway follows a redirect as given. The proxy must follow GitHub's redirect to its download CDN itself
  (gh-proxy does) or rewrite it to itself; a redirect to a blocked host fails as without a mirror.

## Device library URL

The library URL is no longer a setting. Earlier firmware stored `zbLibUrl` in the Zigbee config (`zbCfg` in NVS and in
backups). It is now ignored: the library is always `https://raw.githubusercontent.com/xyzroe/xzg_zigbee_coordinator/ddb`
(the URL flashed gateways already use), through the mirror when one is set. A custom value (fork, local server) is
reported once in the log at boot (`own library URL ... ignored`); the old default (`zigbee-db` branch) and the project URL
need nothing. The repository and the `ddb` branch stay where they are.

## Trust

A mirror sees and serves everything listed above, so it can serve **different files**. What the gateway checks:

- firmware: size and SHA-256 of every file against `manifest.json` (app, web FS, loader), checked before the switch by
  the app and by the loader; ESP-IDF's own image check (header, checksum, appended SHA-256) on boot, rollback when the
  new app does not confirm itself. **These hashes come from the same `manifest.json`**, which arrives through the mirror:
  they catch broken or truncated downloads, not a malicious mirror. Releases are not signed and Secure Boot is not used,
  so a hostile mirror could install its own firmware.
- radio firmware: file format and CRC checks of the image (`.hex`, `.gbl`, `.bin`) and a dry pass before writing; no signature.
- device library: JSON descriptions only (no code), size limits of the component.

Use a mirror you trust (ideally your own), and clear the setting when GitHub is reachable again.

## Running your own proxy

Any HTTPS server that serves `GET <prefix><GitHub URL>` with the GitHub response works. Options:

- [hunshcn/gh-proxy](https://github.com/hunshcn/gh-proxy): a Cloudflare Worker (`index.js`, free tier) or its Python
  Docker image (`hunsh/gh-proxy-py`); set `PREFIX` when the worker is not on `/`. It serves releases, raw files and
  archives, not `api.github.com`.
- nginx on a VPS outside the restricted network (with a public certificate, e.g. Let's Encrypt), allowing only GitHub hosts:

```nginx
location ~ ^/(https://(github\.com|raw\.githubusercontent\.com|api\.github\.com|objects\.githubusercontent\.com|release-assets\.githubusercontent\.com|codeload\.github\.com)/.*)$ {
    resolver 1.1.1.1;
    proxy_pass $1$is_args$args;
    proxy_ssl_server_name on;
    proxy_intercept_errors on;
    error_page 301 302 307 = @follow;       # follow GitHub's CDN redirect here, not on the gateway
    add_header Access-Control-Allow-Origin * always;
}
location @follow { resolver 1.1.1.1; set $l $upstream_http_location; proxy_pass $l; proxy_ssl_server_name on; }
```

Keep the proxy limited to GitHub hosts; an open proxy is abused quickly.

For web development `tools/web/devserver.mjs` has the same thing on `/ghproxy/` (GitHub hosts only); start it with
`XZG_GH_MIRROR=http://localhost:3000/ghproxy/` and a `mock-*` device to see the web UI use a mirror.
