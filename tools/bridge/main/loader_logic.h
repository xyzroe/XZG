// LOADER: decisions without IDF headers (host test: test/test_loader_logic.c). Keys and operations: main/ldr_proto.h.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../../main/ldr_proto.h"
#include "../../../main/xzg_parts.h"

#define LDR_CRASH_MAX   3     // panics of the loader itself in a row: page only
#define LDR_ABRT_MAX    2     // starts given back to an app that was reset (not crashed) before it confirmed itself
#define LDR_TRIES       3     // attempts for the command before anything else is tried
#define LDR_UPLOAD_WAIT 600   // s without an upload before the intact old app is started again

enum ldr_do {
    LDR_DO_BOOT,         // start the app (it is verified first; without a valid app or web FS the page stays)
    LDR_DO_BOOT_ABORTED, // same for an app in state ABORTED: a power cut or restart in its first seconds is no crash
    LDR_DO_CMD,          // download what the command asks for
    LDR_DO_WAIT,         // page, wait for an upload
    LDR_DO_LAST,         // install the last good release by itself
    LDR_DO_REJECT,       // command this loader cannot do: report it, then as LDR_DO_BOOT
    LDR_DO_DROP,         // command is over (one-shot) or void: report it, then as LDR_DO_BOOT
    LDR_DO_PAGE,         // recovery page, the user decides
};

struct ldr_in {
    uint8_t op, ver;
    bool running;        // state RUNNING: an earlier start of the loader already took this command
    bool intact;         // app0 verifies and the web FS is there: the device works without the command
    bool replaced;       // app0 verifies but is not the app that wrote the command (USB flash)
    bool aborted;        // otadata: the app was started and did not confirm itself
    bool crash;          // this start follows a panic or watchdog reset
    uint8_t crashes;     // panics of the loader in a row
    uint8_t abrt;        // LDR_K_ABRT
    uint8_t autodone;    // LDR_K_AUTO
    bool has_last;       // last_url and last_sha exist
    bool last_same;      // app0 already holds exactly the last good release: installing it again cannot help
};

static inline enum ldr_do ldr_decide(const struct ldr_in *i)
{
    if (i->crashes >= LDR_CRASH_MAX) return LDR_DO_PAGE;
    if (i->op && i->ver && i->ver <= LDR_PROTO) {
        /* never over a firmware somebody flashed after the command, e.g. a fix for the one that kept crashing */
        if (i->replaced) return LDR_DO_DROP;
        /* a command counts for one start of the loader; later starts go on with it only if the device needs that. Not op 6:
           app0 may hold the bridge, which verifies too */
        if (i->running && i->intact && i->op >= LDR_OP_APP_URL && i->op <= LDR_OP_FS_UPLOAD) return LDR_DO_DROP;
    }
    bool recover = i->op == LDR_OP_RECOVER && i->ver && i->ver <= LDR_PROTO;
    if (i->op && !recover) {
        if (!i->ver || i->ver > LDR_PROTO) return LDR_DO_REJECT;
        if (i->op == LDR_OP_APP_URL || i->op == LDR_OP_FS_URL || i->op == LDR_OP_APP_FS_URL) return LDR_DO_CMD;
        if (i->op == LDR_OP_APP_UPLOAD || i->op == LDR_OP_FS_UPLOAD) return LDR_DO_WAIT;
        return LDR_DO_REJECT;
    }
    if (!recover && !i->aborted) return LDR_DO_BOOT;
    if (!recover && !i->crash && i->abrt < LDR_ABRT_MAX) return LDR_DO_BOOT_ABORTED;
    return i->has_last && !i->last_same && !i->autodone ? LDR_DO_LAST : LDR_DO_PAGE;
}

// Why the page is up after a crash loop. good: a last good build is recorded; same: it is the one that crashes
static inline const char *ldr_crash_text(bool good, bool same)
{
    return !good ? "the firmware keeps crashing, no good build is known: upload another one"
         : same  ? "the firmware keeps crashing, it is the last good build itself: upload another one"
                 : "the firmware keeps crashing: upload the last good build again";
}

// parts an operation installs (LDR_DONE_* bits)
static inline uint8_t ldr_parts(uint8_t op)
{
    return op == LDR_OP_APP_URL ? LDR_DONE_APP : op == LDR_OP_FS_URL ? LDR_DONE_FS :
           op == LDR_OP_APP_FS_URL ? LDR_DONE_APP | LDR_DONE_FS : 0;
}

// Where the next attempt comes from. `first` is what the user or the command asked for. alt < 0: keep to it; alt = 0, 1, ...
// after LDR_TRIES attempts, or at once when the file on the server is not the one we were told (SHA-256 or size differ).
enum ldr_src { LDR_SRC_CMD, LDR_SRC_LAST, LDR_SRC_MANIFEST };
static inline enum ldr_src ldr_next_src(enum ldr_src first, int alt, bool has_last)
{
    if (alt < 0 || first == LDR_SRC_MANIFEST) return first;
    if (first == LDR_SRC_LAST) return alt % 2 ? LDR_SRC_LAST : LDR_SRC_MANIFEST;
    return alt % 3 == 0 ? LDR_SRC_MANIFEST : alt % 3 == 2 ? LDR_SRC_CMD : has_last ? LDR_SRC_LAST : LDR_SRC_MANIFEST;
}
static inline int ldr_backoff_s(int n) { return n == 0 ? 5 : n == 1 ? 30 : n < 6 ? 120 : 600; }

static inline bool ldr_token_valid(const char *t)
{
    size_t n = 0;
    for (; t && t[n]; n++)
        if (n >= LDR_TOKEN_LEN || !((t[n] >= '0' && t[n] <= '9') || (t[n] >= 'a' && t[n] <= 'f'))) return false;
    return n == LDR_TOKEN_LEN;
}
// want: token of the command, "" = none needed. Runs in constant time for a header of the right length.
static inline bool ldr_token_ok(const char *want, const char *got)
{
    if (!want[0]) return true;
    if (!ldr_token_valid(want) || !got || strlen(got) != LDR_TOKEN_LEN) return false;
    volatile uint8_t d = 0;
    for (int i = 0; i < LDR_TOKEN_LEN; i++) d |= (uint8_t)(want[i] ^ got[i]);
    return d == 0;
}

// Layout of the installed table from the size of app0 (not from the chip); NULL = none of ours
static inline const xzg_layout_t *ldr_layout(uint32_t app_size)
{
    for (unsigned i = 0; i < sizeof XZG_LAYOUTS / sizeof XZG_LAYOUTS[0]; i++)
        if (XZG_LAYOUTS[i].app_size == app_size) return &XZG_LAYOUTS[i];
    return NULL;
}

// "<dir of url>/manifest.json", or -1. For a rolling tag (nightly) it describes what replaced the vanished file.
static inline int ldr_manifest_url(const char *url, char *out, size_t n)
{
    const char *s = strrchr(url, '/');
    if (!s || s < url + 9 || s[-1] == '/') return -1;   // needs a path after http://host
    int r = snprintf(out, n, "%.*s/manifest.json", (int)(s - url), url);
    return r < 0 || (size_t)r >= n ? -1 : 0;
}
// File of a release next to its manifest; ".../latest/download/manifest.json" is pinned to the tag, so that a release
// published in between cannot mix files.
static inline int ldr_file_url(const char *manifest_url, const char *tag, const char *file, char *out, size_t n)
{
    static const char L[] = "/latest/download/";
    const char *l = strstr(manifest_url, L), *s = strrchr(manifest_url, '/');
    if (!s || !file[0]) return -1;
    int r = l && tag[0] ? snprintf(out, n, "%.*s/download/%s/%s", (int)(l - manifest_url), manifest_url, tag, file)
                        : snprintf(out, n, "%.*s/%s", (int)(s - manifest_url), manifest_url, file);
    return r < 0 || (size_t)r >= n ? -1 : 0;
}

// LittleFS image: "littlefs" at byte 8 of block 0 or 1 (the superblock pair, 4 KB blocks)
static inline bool ldr_fs_magic(const uint8_t *blk0, const uint8_t *blk1)
{
    return !memcmp(blk0 + 8, "littlefs", 8) || !memcmp(blk1 + 8, "littlefs", 8);
}
// Block of the pair to write first: the newer revision (u32 at byte 0). A cut between the two leaves the newest state.
static inline int ldr_fs_newer(const uint8_t *blk0, const uint8_t *blk1)
{
    bool v0 = !memcmp(blk0 + 8, "littlefs", 8), v1 = !memcmp(blk1 + 8, "littlefs", 8);
    if (v0 != v1) return v1;
    uint32_t a = 0, b = 0;
    for (int i = 3; i >= 0; i--) { a = a << 8 | blk0[i]; b = b << 8 | blk1[i]; }
    return (int32_t)(b - a) > 0;
}
