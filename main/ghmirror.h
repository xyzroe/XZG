// GitHub mirror (docs/GITHUB_MIRROR.md). systemCfg.ghMirror holds one of two styles, told apart by the scheme:
//   "kkgithub.com"           REPLACE the GitHub host (host-replacement mirrors kkgithub.com, bgithub.xyz ...):
//       github.com -> D, api./codeload.github.com -> api.D/codeload.D, raw./objects./release-assets./avatars.githubusercontent.com -> raw.D ...
//   "https://gh-proxy.com/"  PREFIX: the mirror address is put in front of the full GitHub URL (gh-proxy.com, ghproxy.net ...)
// Empty = GitHub directly. Path and query stay. Host test: tools/test/ghmirror_test.c; the web has the same rule (functions.js ghUrl).
#pragma once
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define GHM_MAX 80 // ghMirror[80]: a domain or a prefix of up to 79 chars
#define GHM_PX "https://"

// n chars of s = a lowercase DNS name with at least one dot: letters, digits, '-', '.'
static inline bool ghm_host(const char *s, size_t n)
{
    if (!n || s[0] == '.' || s[0] == '-' || s[n - 1] == '.' || s[n - 1] == '-' || !memchr(s, '.', n)) return false;
    for (size_t i = 0; i < n; i++)
    {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.')) return false;
        if (c == '.' && (s[i + 1] == '.' || s[i + 1] == '-' || s[i - 1] == '-')) return false;
    }
    return true;
}

static inline bool ghm_prefix(const char *m) { return m && !strncmp(m, GHM_PX, 8); }

// empty (= GitHub directly), a domain (replace) or "https://<domain>/[path/]" (prefix, path: A-Z a-z 0-9 - . _ ~ /)
static inline bool ghm_valid(const char *d)
{
    size_t n = d ? strlen(d) : 0;
    if (!n) return d != NULL;
    if (n >= GHM_MAX) return false;
    if (!ghm_prefix(d)) return ghm_host(d, n);
    const char *h = d + 8, *sl = strchr(h, '/');
    if (!sl || d[n - 1] != '/' || !ghm_host(h, (size_t)(sl - h))) return false;
    for (const char *c = sl; *c; c++)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("-._~/", *c)) || (*c == '/' && c[1] == '/'))
            return false;
    return true;
}

// what a user typed -> the stored form in out (check it with ghm_valid). prefix = the "prefix" switch.
// replace: "https://KKGitHub.com/" -> "kkgithub.com"; prefix: "gh-proxy.com", "HTTPS://Gh-Proxy.com" -> "https://gh-proxy.com/"
// ("http://..." stays and fails the check: the mirror is https only)
static inline bool ghm_ci(const char *s, const char *lc) // s starts with lc, ASCII case-insensitive (':' '/' unchanged by | 0x20)
{
    for (; *lc; s++, lc++)
        if (!*s || (*s | 0x20) != *lc) return false;
    return true;
}

static inline void ghm_normalize(const char *in, bool prefix, char *out, size_t sz)
{
    while (*in == ' ') in++;
    size_t n = strlen(in), k = 0, h = 0;
    while (n && in[n - 1] == ' ') n--;
    if (ghm_ci(in, "http://"))
    {
        snprintf(out, sz, "http://"); // refused by ghm_valid
        return;
    }
    if (ghm_ci(in, "https://")) h = 8;
    while (n > h && in[n - 1] == '/') n--;
    if (n <= h)
    {
        if (sz) out[0] = '\0'; // empty = GitHub directly
        return;
    }
    if (prefix)
        k = (size_t)snprintf(out, sz, GHM_PX);
    for (bool host = true; h < n; h++) // host lowercased; the path (prefix only, in a domain it stays invalid) as typed
    {
        host = host && in[h] != '/';
        if (k + 1 < sz) out[k++] = (host && in[h] >= 'A' && in[h] <= 'Z') ? in[h] + 32 : in[h];
    }
    if (prefix && k + 1 < sz) out[k++] = '/'; // the trailing '/' (trimmed above) is always there
    if (sz) out[k < sz ? k : sz - 1] = '\0';
}

// esp_http_client_get_url() gives "https://host:443/path": drop the default port so ghm_url sees the bare host
static inline void ghm_drop_443(char *url)
{
    if (!url || strncmp(url, "https://", 8)) return;
    char *h = url + 8, *e = h + strcspn(h, "/?");
    if (e - h > 4 && !strncmp(e - 4, ":443", 4)) memmove(e - 4, e, strlen(e) + 1);
}

// url on a GitHub host -> through the mirror in buf; otherwise (or no mirror, or no room) url itself
static inline const char *ghm_url(const char *mirror, const char *url, char *buf, size_t sz)
{
    static const char *const hosts[][2] = {
        {"github.com", ""}, {"api.github.com", "api."}, {"codeload.github.com", "codeload."},
        {"raw.githubusercontent.com", "raw."}, {"objects.githubusercontent.com", "objects."},
        {"release-assets.githubusercontent.com", "release-assets."}, {"avatars.githubusercontent.com", "avatars."}};
    if (!mirror || !*mirror || !url || strncmp(url, "https://", 8)) return url;
    const char *h = url + 8;
    for (size_t i = 0; i < sizeof(hosts) / sizeof(hosts[0]); i++)
    {
        size_t l = strlen(hosts[i][0]);
        if (strncmp(h, hosts[i][0], l) || (h[l] != '/' && h[l] != '\0' && h[l] != '?')) continue;
        size_t r = ghm_prefix(mirror) ? (size_t)snprintf(buf, sz, "%s%s", mirror, url)
                                      : (size_t)snprintf(buf, sz, "https://%s%s%s", hosts[i][1], mirror, h + l);
        return r < sz ? buf : url;
    }
    return url;
}

#ifdef ESP_PLATFORM
#include <stdlib.h>
#include <strings.h>
#include "esp_http_client.h"
// After esp_http_client_set_redirection(): a redirect to a GitHub host (github.com -> release-assets.githubusercontent.com
// ...) goes through the mirror too, so a mirror that passes GitHub's Location on unchanged still works. A Location the
// mirror already rewrote ("https://gh-proxy.com/https://release-assets...", "/https://github.com/...") is not a GitHub host: kept.
static inline void ghm_redirect(esp_http_client_handle_t hc, const char *mirror)
{
    enum { N = 1536 }; // the CDN redirect target is ~1 KB long
    if (!mirror || !*mirror) return;
    char *loc = malloc(2 * N);
    if (!loc) return;
    if (esp_http_client_get_url(hc, loc, N) == ESP_OK && strlen(loc) < N - 1)
    {
        ghm_drop_443(loc);
        const char *u = ghm_url(mirror, loc, loc + N, N);
        if (u != loc) esp_http_client_set_url(hc, u);
    }
    free(loc);
}

// A relative Location ("/https://github.com/..." of ghproxy.net) is resolved against the current host. ESP-IDF 6
// refuses it in esp_http_client_set_redirection (only "https://" targets after an https origin, ESP_ERR_HTTP_REDIRECT_DOWNGRADE),
// so the client keeps the Location itself: .event_handler = ghm_http_event, .user_data = a ghm_rel_t, then ghm_follow().
typedef struct { char loc[512]; } ghm_rel_t; // only a relative Location is kept ("" otherwise, also when too long)
static inline esp_err_t ghm_http_event(esp_http_client_event_t *e)
{
    ghm_rel_t *r = (ghm_rel_t *)e->user_data;
    if (r && e->event_id == HTTP_EVENT_ON_HEADER && e->header_key && e->header_value && !strcasecmp(e->header_key, "Location"))
    {
        const char *v = e->header_value;
        r->loc[0] = '\0';
        if (v[0] == '/' && v[1] != '/' && strlen(v) < sizeof(r->loc)) strcpy(r->loc, v);
    }
    return ESP_OK;
}
// instead of esp_http_client_set_redirection() after a 3xx: a relative Location stays on the same https host
static inline esp_err_t ghm_follow(esp_http_client_handle_t hc, ghm_rel_t *r, const char *mirror)
{
    esp_err_t e = r && r->loc[0] ? esp_http_client_set_url(hc, r->loc) : esp_http_client_set_redirection(hc);
    if (r) r->loc[0] = '\0';
    if (e == ESP_OK) ghm_redirect(hc, mirror);
    return e;
}
#endif
