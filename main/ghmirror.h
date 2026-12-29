// GitHub mirror (prefix proxy, docs/GITHUB_MIRROR.md): systemCfg.ghMirror = "https://proxy.example/" turns
// https://github.com/... into https://proxy.example/https://github.com/... Header-only, host test: tools/test/ghmirror_test.c
#pragma once
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define GHM_MAX 64 // ghMirror[64]: prefix + the library URL (64) fit the coordinator's 127-char URL

// an empty prefix (= GitHub directly) or https://host[/path]/ with no spaces, quotes, query or fragment
static inline bool ghm_valid(const char *p)
{
    size_t n = p ? strlen(p) : 0;
    if (!n) return p != NULL;
    if (n >= GHM_MAX || strncmp(p, "https://", 8) || n < 12 || p[8] == '/' || p[n - 1] != '/') return false;
    for (const char *c = p; *c; c++)
        if (*c <= ' ' || *c >= 0x7f || strchr("\"'<>\\`?#{}|^", *c)) return false;
    return true;
}

// url on a GitHub host -> mirror prefix + url in buf; otherwise (or no mirror, or no room) url itself
static inline const char *ghm_url(const char *mirror, const char *url, char *buf, size_t sz)
{
    static const char *const hosts[] = {"github.com/", "raw.githubusercontent.com/", "objects.githubusercontent.com/",
                                        "release-assets.githubusercontent.com/", "codeload.github.com/", "api.github.com/"};
    if (!mirror || !*mirror || !url || strncmp(url, "https://", 8)) return url;
    for (size_t i = 0; i < sizeof(hosts) / sizeof(hosts[0]); i++)
        if (!strncmp(url + 8, hosts[i], strlen(hosts[i])))
            return (size_t)snprintf(buf, sz, "%s%s", mirror, url) < sz ? buf : url;
    return url;
}
