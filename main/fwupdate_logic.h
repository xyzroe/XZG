#ifndef FWUPDATE_LOGIC_H
#define FWUPDATE_LOGIC_H

// Pure updater logic without ESP-IDF dependencies; unit-tested on the host (tools/test/fwupdate_logic_test.c).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ldr_proto.h"
#define FWU_DEFAULT_REPO XZG_RELEASE_REPO
#define FWU_MARK_VALID_S 30 // uptime after which a new build confirms itself (no rollback by the bootloader any more)
#define FWU_GOOD_S 600      // uptime after which this build is the "last good release" of the loader

// Later than the confirmation: a build that starts but crashes after a minute must not replace the good one it came after
static inline bool fwul_is_good(int64_t up_s, bool confirmed)
{
    return confirmed && up_s >= FWU_GOOD_S;
}

// [A-Za-z0-9_.-]+ of `n` characters
static inline bool fwul_name_n(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
    {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-'))
        {
            return false;
        }
    }
    return n > 0;
}

// ^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$ that fits a buffer of `size`
static inline bool fwul_repo_valid(const char *s, size_t size)
{
    const char *sl = s ? strchr(s, '/') : NULL;
    return sl && strlen(s) < size && fwul_name_n(s, sl - s) && fwul_name_n(sl + 1, strlen(sl + 1));
}

static inline bool fwul_ends_dirty(const char *s)
{
    size_t n = strlen(s);
    return n >= 6 && strcmp(s + n - 6, "-dirty") == 0;
}

// Usable in a release URL; a dirty build never has a release
static inline bool fwul_tag_valid(const char *s, size_t size)
{
    return s && (s[0] == 'v' || (s[0] >= '0' && s[0] <= '9') || strcmp(s, "nightly") == 0) && strlen(s) < size && fwul_name_n(s, strlen(s)) && !fwul_ends_dirty(s);
}

// Any GitHub release tag picked by the user in the web release list (not only our v<date>-<hash>)
static inline bool fwul_pick_tag_valid(const char *s, size_t size)
{
    return s && strlen(s) < size && fwul_name_n(s, strlen(s));
}

// Plain git hash (not "nogit", not "-dirty")
static inline bool fwul_rev_valid(const char *s)
{
    size_t n = s ? strlen(s) : 0;
    return n >= 7 && n <= 40 && strspn(s, "0123456789abcdef") == n;
}

// 64 hex digits -> 32 bytes
static inline bool fwul_sha_parse(const char *s, uint8_t out[32])
{
    if (!s || strlen(s) != 64)
    {
        return false;
    }
    for (int i = 0; i < 64; i++)
    {
        char c = s[i];
        int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (v < 0)
        {
            return false;
        }
        out[i / 2] = i & 1 ? (out[i / 2] | v) : (uint8_t)(v << 4);
    }
    return true;
}

// Release asset name from the manifest: becomes the last part of the download URL
static inline bool fwul_file_valid(const char *s, size_t size)
{
    size_t n = s ? strlen(s) : 0;
    return n && n < size && s[0] != '.' && strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-") == n;
}

// Unknown own commit time (0): any other tag counts as newer
static inline bool fwul_newer(uint32_t rel_ts, const char *rel_tag, uint32_t own_ts, const char *own_tag)
{
    return own_ts ? rel_ts > own_ts : strcmp(rel_tag, own_tag) != 0;
}

// The scheduler installs a release once: when it was handed to the loader before and this build is still another one, it
// did not start (rolled back) or could not be installed. Only the user may try it again.
static inline bool fwul_auto_ok(uint32_t rel_ts, uint32_t tried_ts, uint32_t own_ts)
{
    return rel_ts != tried_ts || own_ts == tried_ts;
}

// strlcpy that never cuts a UTF-8 sequence
static inline void fwul_copy_utf8(char *dst, const char *src, size_t size)
{
    size_t n = strlen(src);
    if (n >= size)
    {
        n = size - 1;
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80)
        {
            n--;
        }
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

// Retry delay after `fails` consecutive failures: 1, 2, 4 ... 60 min
static inline uint32_t fwul_backoff_s(unsigned fails)
{
    uint32_t s = fails >= 7 ? 3600 : 60u << (fails ? fails - 1 : 0);
    return s > 3600 ? 3600 : s;
}

#endif

// Loader command for a release install. Op 6 (app + web FS in one loader run, as after the bridge) when the installed
// loader speaks protocol 2 (lproto 0 = unknown: it never reported, keep to op 1), the release has a web FS file and that
// differs from the running one. Otherwise op 1: the new app updates the web FS itself (fsStale -> job_fs).
static inline uint8_t fwul_install_op(uint8_t lproto, bool fs_asset, bool fs_differs)
{
    return lproto >= 2 && fs_asset && fs_differs ? 6 : 1;
}
