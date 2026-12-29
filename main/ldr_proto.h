// App / bridge <-> loader contract, protocol v2: NVS namespace "ldr" (partition nvs). The ONLY definition of these names;
// main/ldr_logic.h and tools/bridge/main/loader.h include it. Plain C, no IDF headers. Text: docs/PARTITIONS.md.
#pragma once

#define LDR_NS "ldr"
#define LDR_PROTO 2
#define LDR_URL_MAX 256
#define LDR_MSG_MAX 96
#define LDR_FROM_LEN 8
#define LDR_TOKEN_LEN 32               // lower-case hex characters

enum {
    LDR_OP_NONE = 0,
    LDR_OP_APP_URL = 1,                // download the app
    LDR_OP_APP_UPLOAD = 2,             // open the page and wait for an app upload
    LDR_OP_FS_URL = 3,                 // download the web FS (keys url/size/sha)
    LDR_OP_FS_UPLOAD = 4,              // open the page and wait for a web FS upload
    LDR_OP_CERTS_URL = 5,              // reserved: the app writes the certs partition itself
    LDR_OP_APP_FS_URL = 6,             // v2: app (url/size/sha) and web FS (fsurl/fssize/fssha); after the bridge, recovery
    LDR_OP_RECOVER = 7,                // v2: the app gave up (crash loop): offer / install the last good release
};
enum { LDR_ST_PENDING = 0, LDR_ST_RUNNING = 1, LDR_ST_OK = 2, LDR_ST_FAILED = 3, LDR_ST_NONE = 0xFF };

// Command: written by the app or the bridge. Write LDR_K_OP last, it makes the command live.
#define LDR_K_VER      "ver"           // u8   protocol of the command
#define LDR_K_OP       "op"            // u8   LDR_OP_*
#define LDR_K_SEQ      "seq"           // u32  matches a result to its command
#define LDR_K_URL      "url"           // str
#define LDR_K_SIZE     "size"          // u32  0 / missing = unknown
#define LDR_K_SHA      "sha"           // blob 32 bytes, SHA-256
#define LDR_K_FS_URL   "fsurl"         // str  v2, op 6
#define LDR_K_FS_SIZE  "fssize"        // u32  v2
#define LDR_K_FS_SHA   "fssha"         // blob v2
#define LDR_K_FROM     "from"          // blob LDR_FROM_LEN: start of app_elf_sha256 of the app that wrote the command. Another app in app0 now = the command is void
#define LDR_K_TOKEN    "tok"           // str  v2, LDR_TOKEN_LEN hex. Present: every POST to the loader needs LDR_TOKEN_HDR
// Result: written by the loader, published and erased by the app at its next start
#define LDR_K_STATE    "state"         // u8   LDR_ST_*
#define LDR_K_DONE     "done"          // u8   v2, LDR_DONE_* bits: installed parts, a retry skips them
#define LDR_K_TRIES    "tries"         // u8
#define LDR_K_ERR      "err"           // i32  esp_err_t
#define LDR_K_MSG      "msg"           // str
// Written by the loader at every start, never erased
#define LDR_K_LPROTO   "lproto"        // u8   LDR_PROTO of the loader
#define LDR_K_LVER     "lver"          // str
// Private to the loader (kept across commands, the app leaves them alone)
#define LDR_K_ABRT     "abrt"          // u8   starts given back to an app that was reset before it confirmed itself
#define LDR_K_AUTO     "auto"          // u8   1 = the last good release was installed automatically, do not repeat that (until a build is good)
// Private to the app, the loader leaves it alone
#define LDR_K_GHM      "ghm"           // str  GitHub mirror (main/ghmirror.h): domain or https prefix, the loader moves GitHub URLs to it; missing = GitHub
#define LDR_K_CRASH    "crash"         // u32  crash resets of this build without 10 minutes of uptime in between (ldr_logic.h)
// Release the loader installed last but the app has not confirmed yet: loader writes, app moves it to last_* on confirm
#define LDR_K_CAND_URL  "cand_url"
#define LDR_K_CAND_SIZE "cand_size"
#define LDR_K_CAND_SHA  "cand_sha"
// Last good release: written ONLY by an app that confirmed itself; read by the loader ("install last good release")
#define LDR_K_LAST_URL  "last_url"
#define LDR_K_LAST_SIZE "last_size"
#define LDR_K_LAST_SHA  "last_sha"
// Last good build, release or not (USB, upload): what it was, for the loader page. There is no copy of the image: one app slot
#define LDR_K_GOOD_VER  "good_ver"     // str  VERSION of the app
#define LDR_K_GOOD_SIZE "good_size"    // u32
#define LDR_K_GOOD_SHA  "good_sha"     // blob 32 bytes, SHA-256 of the .bin file; written last
#define LDR_GOOD_VER_MAX 47

#define LDR_DONE_APP 0x01
#define LDR_DONE_FS  0x02

#define LDR_CONFIRM_HDR "X-Confirm"    // the app restarts into the loader only with "X-Confirm: loader" (ldr_logic.h)
#define LDR_CONFIRM_VAL "loader"
#define LDR_TOKEN_HDR "X-Ldr-Token"    // HTTP request header of the loader page

// Where releases live: ONE place for app, loader and bridge. <base>/latest/download/<file> and <base>/download/<tag>/<file>.
// A local test server with the same paths: idf.py -D XZG_RELEASE_BASE=http://192.168.1.5:8000 ... (main/CMakeLists.txt)
#define XZG_RELEASE_REPO "xyzroe/XZG"
#ifndef XZG_RELEASE_BASE
#define XZG_RELEASE_BASE "https://github.com/" XZG_RELEASE_REPO "/releases"
#endif
