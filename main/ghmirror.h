// GitHub mirror by HOST REPLACEMENT (docs/GITHUB_MIRROR.md). systemCfg.ghMirror = a mirror domain such as "kkgithub.com"
// (empty = GitHub directly). The GitHub hosts map to it the way the Chinese host-replacement mirrors (kkgithub.com,
// bgithub.xyz, ...) name theirs:
//   github.com -> D                 api.github.com, codeload.github.com -> api.D, codeload.D
//   raw / objects / release-assets / avatars .githubusercontent.com -> raw.D, objects.D, release-assets.D, avatars.D
// Path and query stay. Header-only, host test: tools/test/ghmirror_test.c; the web has the same table (functions.js ghUrl).
#pragma once
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define GHM_MAX 64 // ghMirror[64]: a domain of up to 63 chars

// empty (= GitHub directly) or a lowercase DNS name with at least one dot: letters, digits, '-', '.'
static inline bool ghm_valid(const char *d)
{
    size_t n = d ? strlen(d) : 0;
    if (!n) return d != NULL;
    if (n >= GHM_MAX || d[0] == '.' || d[0] == '-' || d[n - 1] == '.' || d[n - 1] == '-' || !strchr(d, '.')) return false;
    for (const char *c = d; *c; c++)
    {
        if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-' || *c == '.')) return false;
        if (*c == '.' && (c[1] == '.' || c[1] == '-' || c[-1] == '-')) return false;
    }
    return true;
}

// "https://kkgithub.com/", "HTTPS://KKGitHub.com" ... -> "kkgithub.com" in place (what a user pastes)
static inline void ghm_normalize(char *d)
{
    char *s = d;
    while (*s == ' ') s++;
    static const char *const schemes[] = {"https://", "http://"};
    for (size_t k = 0; k < 2; k++)
    {
        size_t i = 0, l = strlen(schemes[k]);
        while (i < l && (s[i] | 0x20) == schemes[k][i]) i++; // ':' and '/' are unchanged by | 0x20
        if (i == l) { s += l; break; }
    }
    size_t n = strlen(s);
    while (n && (s[n - 1] == '/' || s[n - 1] == ' ')) n--;
    for (size_t i = 0; i < n; i++) d[i] = (s[i] >= 'A' && s[i] <= 'Z') ? s[i] + 32 : s[i];
    d[n] = '\0';
}

// url on a GitHub host -> the same URL on the mirror host in buf; otherwise (or no mirror, or no room) url itself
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
        if (!strncmp(h, hosts[i][0], l) && (h[l] == '/' || h[l] == '\0'))
            return (size_t)snprintf(buf, sz, "https://%s%s%s", hosts[i][1], mirror, h + l) < sz ? buf : url;
    }
    return url;
}

#ifdef ESP_PLATFORM
#include <stdlib.h>
#include "esp_http_client.h"
// After esp_http_client_set_redirection(): a redirect to a GitHub host (github.com -> release-assets.githubusercontent.com
// ...) is moved to the mirror host too, so a mirror that passes GitHub's Location on unchanged still works.
static inline void ghm_redirect(esp_http_client_handle_t hc, const char *mirror)
{
    enum { N = 1536 }; // the CDN redirect target is ~1 KB long
    if (!mirror || !*mirror) return;
    char *loc = malloc(2 * N);
    if (!loc) return;
    if (esp_http_client_get_url(hc, loc, N) == ESP_OK && strlen(loc) < N - 1)
    {
        const char *u = ghm_url(mirror, loc, loc + N, N);
        if (u != loc) esp_http_client_set_url(hc, u);
    }
    free(loc);
}
#endif
