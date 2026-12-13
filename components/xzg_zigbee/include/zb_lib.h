#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cJSON.h"
#include "esp_err.h"
// Device library client, see docs/ZIGBEE_INTERFACES.md §3 and docs/ZIGBEE_LIBRARY.md.
//
// Split (everything except libclient.c is IDF-free and covered by tests/zigbee):
//   include/zb_lib.h     - public API + data model (this file)
//   library/zb_fmt.c     - hash, index/description parser, warnings
//   library/zb_lru.c     - LRU table, negative cache
//   library/zb_libcore.c - client state machine (cache, ETag, backoff), I/O through hooks
//   library/libclient.c  - ESP side: esp_http_client + crt bundle, LittleFS, zb_lib task

#define ZB_LIB_SCHEMA 1   // v1 description files ("s":1); v2 descriptions carry no "s"
#define ZB_LIB_SCHEMA2 2  // library layout the client speaks: v2/index.json -> v2/m/<manuf>.json -> v2/d/<content>.json
#define ZB_LIB_ROOT_HEX 6 // v2 root: hex digits per manufacturer hash prefix
#define ZB_LIB_MAX_ROOT  (8 * 1024)        // max size of v2/index.json
#define ZB_LIB_MAX_MANUF (12 * 1024)       // max size of one v2/m/<hash>.json
#define ZB_LIB_MANUF_FILES 32              // cached manufacturer files (oldest removed)
#define ZB_LIB_CACHE_DIR   "/fs_data/zb/lib" // LittleFS is mounted at /fs_data; "/zb/lib" in §3.3
#define ZB_LIB_MAX_DESC    (32 * 1024)       // max size of one /v1/<hash>.json
#define ZB_LIB_MAX_INDEX   (64 * 1024)       // max size of v1 index.json (tools/tests only)
#define ZB_LIB_MAX_BYTES   (256 * 1024)      // LRU limit, §3.3
#define ZB_LIB_MAX_FILES   500
#define ZB_LIB_NEG_TTL_S   (24u * 3600u)     // negative cache: 24 h
#define ZB_LIB_INDEX_TTL_S (24u * 3600u)     // index refresh: once per day
#define ZB_LIB_REQ_GAP_S   1u                // max 1 request/s
#define ZB_LIB_URL_MAX     127               // zbLibUrl[128]

// Field limits of zb_desc_t (longer strings/lists are truncated, "trunc" marks it).
#define ZB_LIB_MANUF_MAX 32
#define ZB_LIB_MODEL_MAX 32
#define ZB_LIB_TEXT_MAX  63
#define ZB_LIB_NAME_MAX  30 // zb_lib_ref_t stays 32 bytes (aligned)
#define ZB_LIB_MAX_REF   64  // entries in each of exp/prop/act
#define ZB_LIB_MAX_BIND  32
#define ZB_LIB_MAX_REP   48

typedef struct { uint8_t ep; char name[ZB_LIB_NAME_MAX + 1]; } zb_lib_ref_t;       // (ep, name)
typedef struct { uint8_t ep; uint16_t c; } zb_lib_bind_t;                         // binding
typedef struct { uint8_t ep; uint16_t c, a; uint8_t t; uint16_t min, max; int32_t ch; } zb_lib_rep_t; // reporting

// Parsed description of one manufacturer+model pair (shared per hash, refcounted).
typedef struct zb_desc {
  uint32_t hash, refs;            // hash = hash of the FILE (wildcard entries: see ZIGBEE_LIBRARY.md)
  char manuf[ZB_LIB_MANUF_MAX + 1], model[ZB_LIB_MODEL_MAX + 1]; // "m", "n"; "" = wildcard
  char vendor[ZB_LIB_NAME_MAX + 1], text[ZB_LIB_TEXT_MAX + 1];   // "v", "d"
  bool multi;                     // "ep" lists were expanded from an endpoint array (homed "multiple")
  uint16_t n_exp, n_prop, n_act;
  zb_lib_ref_t *exp, *prop, *act; // "e", "p", "a"
  uint16_t n_bind, n_rep;
  zb_lib_bind_t *bind;            // "b"
  zb_lib_rep_t *rep;              // "r"
  cJSON *options;                 // "o" (kept as-is, NULL when absent)
  uint16_t trunc;                 // bit 0..4: exp/prop/act/bind/rep had more items than the limit
  uint16_t bad;                   // bit 0..4: an item of that list was dropped (bad shape/long name)
} zb_desc_t;

enum { ZB_FMT_OK = 0, ZB_FMT_E_ARG, ZB_FMT_E_JSON, ZB_FMT_E_SCHEMA, ZB_FMT_E_MISMATCH, ZB_FMT_E_NOMEM };

// ---- hash / parser (zb_fmt.c) ----
uint32_t zb_lib_hash(const char *manuf, const char *model); // FNV-1a32(lower(manuf)+0x1f+model)
void zb_lib_hash_str(uint32_t hash, char out[9]);           // 8 lowercase hex chars + NUL
int zb_fmt_hash_parse(const char *s, uint32_t *out);        // 8 hex chars -> hash, else ZB_FMT_E_ARG
// Lookup order for a device: exact (manuf,model), then manuf with any model, then model with
// any manufacturer. Returns the count (1..3), out[0] == zb_lib_hash(manuf, model).
int zb_fmt_candidates(const char *manuf, const char *model, uint32_t out[3]);
// index.json -> sorted unique hash array (allocated with zb_fmt_alloc, free with zb_fmt_free).
// NULL and *schema on bad JSON. count may be NULL.
uint32_t *zb_fmt_index_load(const char *json, size_t len, int *schema, int *count);
bool zb_fmt_index_test(const uint32_t *sorted, int count, uint32_t hash);
// v2 chain (docs/ZIGBEE_LIBRARY.md "Format v2"): FNV-1a32(lower(manuf)); FNV-1a32 of a file body
uint32_t zb_lib_manuf_hash(const char *manuf);
uint32_t zb_lib_text_hash(const char *text, size_t len);
// v2/index.json -> sorted array of manufacturer hash prefixes (top 4*ZB_LIB_ROOT_HEX bits), NULL unless "s" == 2
uint32_t *zb_fmt_root_load(const char *json, size_t len, int *schema, int *count);
bool zb_fmt_root_test(const uint32_t *sorted, int count, uint32_t manuf_hash);
// v2/m/<hash>.json: content hash of model ("" = any model of manuf) -> OK; E_MISMATCH = not listed or other
// manufacturer (hash collision); E_JSON
int zb_fmt_manuf_find(const char *json, size_t len, const char *manuf, const char *model, uint32_t *desc);

// Parse a description. v1 ("s":1, "m"/"n"): manuf/model = what the device reported (NULL/"" = accept any).
// v2 (no "s"): manuf/model = the identity matched in the chain ("" = wildcard part), copied into the result.
// Error codes in *err (if non-NULL): E_SCHEMA ("s" != ZB_LIB_SCHEMA), E_MISMATCH (other
// manuf/model: hash collision), E_JSON, E_NOMEM. Result has refs = 1.
zb_desc_t *zb_fmt_desc_parse(const char *json, size_t len, const char *manuf, const char *model, int *err);
void zb_fmt_desc_free(zb_desc_t *d); // only when refs == 1 (the callers use zb_lib_release)
const zb_lib_ref_t *zb_fmt_ref_find(const zb_lib_ref_t *list, uint16_t n, uint8_t ep, const char *name);
// true when keys are suffixed "_<ep>" (homed "multiple" or more than one endpoint in "e")
bool zb_fmt_multi_ep(const zb_desc_t *d);
// writes name or name_<ep> into out, returns out
char *zb_fmt_key(char *out, size_t outlen, const char *name, uint8_t ep, bool multi);
// Names of list kind (0 = exp, 1 = prop, 2 = act) for which known() returns false, unique,
// comma-separated in out. Returns the number of unknown names.
typedef bool (*zb_lib_known_fn)(void *ctx, int kind, const char *name);
int zb_fmt_unknown(const zb_desc_t *d, int kind, zb_lib_known_fn known, void *ctx, char *out, size_t outlen);
// delay before the next retry after "fails" consecutive transport/server failures: 1 -> 5 -> 30 min
uint32_t zb_fmt_backoff_s(uint32_t fails);
// optional allocator of the library (default malloc/free); sizes are rounded up to 4
void *zb_fmt_alloc(size_t n);
void zb_fmt_free(void *p);
void zb_fmt_set_alloc(void *(*malloc_fn)(size_t), void (*free_fn)(void *));

// ---- LRU table / negative cache (zb_lru.c) ----
typedef struct { uint32_t hash; uint32_t atime; uint32_t checked; uint32_t size; } zb_lru_ent_t;
typedef struct { zb_lru_ent_t *e; uint16_t n, cap; } zb_lru_t;
void zb_lru_init(zb_lru_t *l, zb_lru_ent_t *storage, uint16_t cap);
int  zb_lru_find(const zb_lru_t *l, uint32_t hash);                          // index or -1
int  zb_lru_upsert(zb_lru_t *l, uint32_t hash, uint32_t size, uint32_t now); // index or -1 (full)
void zb_lru_remove(zb_lru_t *l, int idx);
void zb_lru_touch(zb_lru_t *l, int idx, uint32_t now);
uint32_t zb_lru_bytes(const zb_lru_t *l);
// least recently used entry whose hash is not in "pinned" (may be NULL); -1 when none
int  zb_lru_victim(const zb_lru_t *l, const uint32_t *pinned, size_t n_pinned);

typedef struct { uint32_t hash; uint32_t until; } zb_neg_ent_t;
typedef struct { zb_neg_ent_t *e; uint8_t n, cap; } zb_neg_t;
void zb_neg_init(zb_neg_t *n, zb_neg_ent_t *storage, uint8_t cap);
void zb_neg_add(zb_neg_t *n, uint32_t hash, uint32_t now); // replaces the oldest when full
bool zb_neg_has(const zb_neg_t *n, uint32_t hash, uint32_t now); // expired = absent
void zb_neg_clear(zb_neg_t *n);
// {"schema":1,"n":[["0a1b2c3d",1765540000],..]}; dump returns out, load returns the count (<0 = bad JSON)
char *zb_neg_dump(const zb_neg_t *n, char *out, size_t outlen);
int  zb_neg_load(zb_neg_t *n, const char *json, size_t len, uint32_t now);

// ---- client state machine (zb_libcore.c) ----
#define ZB_LIB_JOBS_MAX   24   // pending requests
#define ZB_LIB_RAM_MAX    48   // parsed descriptions kept in RAM
#define ZB_LIB_KEEP_MAX   400  // pinned hashes (= maxDevices, D10)
#define ZB_LIB_ETAG_MAX   39

// One GET, filled by the core, performed by io->http_get.
typedef struct {
  const char *url;            // full URL
  const char *etag;           // request If-None-Match, NULL = none
  char *body; size_t cap;     // buffer of the caller (status 200 only)
  size_t len;                 // out: body length
  char etag_out[ZB_LIB_ETAG_MAX + 1]; // out: ETag of the response, "" when absent
  int status;                 // out: HTTP status
} zb_lib_http_t;

typedef struct {
  void *ctx;
  // 0 = ok (status valid), <0 = transport error. Called without the lock.
  int (*http_get)(void *ctx, zb_lib_http_t *r);
  // names are relative to the cache dir. read: bytes, -1 missing, -2 larger than cap.
  int (*fs_read)(void *ctx, const char *name, char *buf, size_t cap);
  int (*fs_write)(void *ctx, const char *name, const char *buf, size_t len); // atomic, 0 = ok
  int (*fs_remove)(void *ctx, const char *name);                               // 0 ok, -1 missing
  // directory scan: first() then next() until NULL; returns "<hash>.json" entries only
  const char *(*fs_first)(void *ctx, uint32_t *size, uint32_t *mtime);
  const char *(*fs_next)(void *ctx, uint32_t *size, uint32_t *mtime);
  // guards the RAM table and the job list while another task calls request/get/release/keep;
  // never held during http_get and on_done. May be NULL (single task, host tests with threads).
  void (*lock)(void *ctx);
  void (*unlock)(void *ctx);
  // Results, always called from the task that runs zb_libcore_poll(), lock released:
  //   ESP_OK                 d = description, borrowed: keep it with zb_lib_get()
  //   ESP_ERR_NOT_FOUND      404 or not in index -> negative cache 24 h, final
  //   ESP_ERR_NOT_SUPPORTED  index schema > ZB_LIB_SCHEMA (libraryIncompatible), final
  //   ESP_ERR_INVALID_STATE  no libUrl (generic mode), final
  //   ESP_ERR_INVALID_RESPONSE corrupt/oversized file, final
  //   other (timeout etc.)   server/network error: the request stays queued and is retried
  //                          with backoff 1 -> 5 -> 30 min; called again on every attempt
  void (*on_done)(uint32_t key, esp_err_t res, const zb_desc_t *d, void *ctx);
} zb_lib_io_t;

typedef struct zb_libcore zb_libcore_t;

typedef enum { ZB_LIB_COND_OFF, ZB_LIB_COND_OK, ZB_LIB_COND_ERROR } zb_lib_cond_t; // "off"/"ok"/"error"
typedef struct { zb_lib_cond_t cond; uint16_t cached; uint16_t neg; uint32_t reqs; int schema; } zb_lib_stat_t;

// Allocates the core (zb_fmt_alloc), scans the cache dir, loads neg.json. NULL = no memory.
zb_libcore_t *zb_libcore_start(const zb_lib_io_t *io, const char *url, uint32_t now);
// Queue a request; manuf/model are copied (NULL/"" allowed). ESP_ERR_NO_MEM when the queue is full.
esp_err_t zb_libcore_request(zb_libcore_t *c, uint32_t hash, const char *manuf, const char *model);
// Does the work that is due: at most one HTTP request. Returns 1 when a request was made.
int zb_libcore_poll(zb_libcore_t *c, uint32_t now);
// seconds until the next poll() can do something
uint32_t zb_libcore_wait_s(const zb_libcore_t *c, uint32_t now);
void zb_libcore_set_url(zb_libcore_t *c, const char *url);
// hashes of joined devices: their files are never evicted (and unpinned files over the limit go now)
void zb_libcore_keep(zb_libcore_t *c, const uint32_t *hashes, size_t n);
const zb_desc_t *zb_libcore_get(zb_libcore_t *c, uint32_t key); // NULL unless in RAM; +1 ref
void zb_libcore_release(const zb_desc_t *d);
void zb_libcore_stat(zb_libcore_t *c, zb_lib_stat_t *st);
const char *zb_lib_cond_str(zb_lib_cond_t c);

// ---- ESP side (libclient.c) ----
typedef struct {
  const char *url;   // libUrl, "" or NULL = generic mode only (copied)
  const char *root;  // cache directory, NULL = ZB_LIB_CACHE_DIR (created when missing)
  void (*on_done)(uint32_t hash, esp_err_t res, const zb_desc_t *d, void *ctx); // see zb_lib_io_t
  void *ctx;
} zb_lib_cfg_t;

esp_err_t zb_lib_init(const zb_lib_cfg_t *cfg); // starts the zb_lib task; call once after LittleFS is mounted
void zb_lib_set_url(const char *url);              // live change of libUrl
void zb_lib_keep(const uint32_t *hashes, size_t n);
void zb_lib_status(zb_lib_stat_t *st);
esp_err_t zb_lib_request(uint32_t hash, const char *manuf, const char *model);
const zb_desc_t *zb_lib_get(uint32_t hash);
void zb_lib_release(const zb_desc_t *d);
