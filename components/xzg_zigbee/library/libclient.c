// Device library client: zb_lib task, chain <libUrl>/v2/index.json -> v2/m/<manufacturer>.json -> v2/d/<content>.json
// (docs/ZIGBEE_LIBRARY.md "Format v2"), file cache per level (ETag / content hash), LRU, RAM table, negative cache,
// retry with backoff. docs/ZIGBEE_INTERFACES.md §3.3.
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <strings.h>
#include <time.h>
#include <utime.h>
#include "zb_lib.h"
#include "../core/zb_port.h"

static const char *TAG = "zb_lib";

#ifdef ZB_HOST
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#else
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#endif

#define RAM_MAX ZB_LIB_RAM_MAX
#define JOBS ZB_LIB_JOBS_MAX
#define NEG_MAX 32

typedef struct { uint32_t hash; zb_desc_t *d; } ram_ent_t;
typedef struct { uint32_t hash; uint32_t due; uint32_t fails; char manuf[ZB_LIB_MANUF_MAX + 1], model[ZB_LIB_MODEL_MAX + 1]; } job_t;

static struct {
    bool run;
    char url[ZB_LIB_URL_MAX + 1];
    char root[64];
    zb_lib_cfg_t cfg;
    zb_mutex_t *mtx;
    zb_sem_t *wake;
    ram_ent_t ram[RAM_MAX];
    job_t jobs[JOBS];
    zb_neg_ent_t neg_st[NEG_MAX];
    zb_neg_t neg;
    uint32_t reqs;
    zb_lib_cond_t cond;
    uint32_t *mroot; // sorted manufacturer hash prefixes of v2/index.json, NULL = unknown (no filtering)
    int mroot_n, schema;
    uint32_t index_due, reval_gen, reval_done[64];
    int n_reval_done;
    uint32_t keep[ZB_LIB_KEEP_MAX];
    size_t n_keep;
} L;

static uint32_t now_s(void) { return zb_ms() / 1000u; }

// ------------------------------------------------------------------ HTTP
// GET url into a new zb_malloc() buffer sized to the body (Content-Length when known, else cap): *out (NUL
// terminated, caller frees) and *len; a body over cap gives *len = cap + 1 and no buffer. Returns status or <0.
#ifdef ZB_HOST
static int http_get(const char *url, const char *etag, char *etag_out, size_t cap, char **out, size_t *len)
{
    char host[64] = "", path[160] = "/";
    int port = 80;
    etag_out[0] = 0;
    *out = NULL;
    *len = 0;
    if (strncmp(url, "http://", 7))
        return -2; // host build: plain http only
    const char *h = url + 7, *p = strchr(h, '/');
    size_t hl = p ? (size_t)(p - h) : strlen(h);
    if (hl >= sizeof(host))
        return -2;
    memcpy(host, h, hl);
    if (p)
        snprintf(path, sizeof(path), "%s", p);
    char *colon = strchr(host, ':');
    if (colon) {
        *colon = 0;
        port = atoi(colon + 1);
    }
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}, *ai;
    char ps[8];
    snprintf(ps, sizeof(ps), "%d", port);
    if (getaddrinfo(host, ps, &hints, &ai))
        return -1;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct timeval tv = {.tv_sec = 10};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    int r = connect(s, ai->ai_addr, ai->ai_addrlen);
    freeaddrinfo(ai);
    if (r) {
        close(s);
        return -1;
    }
    char req[400];
    int n = snprintf(req, sizeof(req), "GET %s HTTP/1.0\r\nHost: %s\r\n%s%s%sConnection: close\r\n\r\n", path, host,
                     etag && etag[0] ? "If-None-Match: " : "", etag && etag[0] ? etag : "", etag && etag[0] ? "\r\n" : "");
    if (write(s, req, n) != n) {
        close(s);
        return -1;
    }
    size_t rcap = cap + 2048, got = 0;
    char *buf = malloc(rcap + 1);
    ssize_t k;
    while (buf && got < rcap && (k = read(s, buf + got, rcap - got)) > 0)
        got += k;
    close(s);
    if (!buf)
        return -1;
    buf[got] = 0;
    int status = 0;
    char *body = strstr(buf, "\r\n\r\n");
    if (sscanf(buf, "HTTP/%*s %d", &status) != 1 || !body) {
        free(buf);
        return -1;
    }
    *body = 0;
    const char *et = strcasestr(buf, "\r\nETag:");
    if (et) {
        et += 7;
        while (*et == ' ')
            et++;
        size_t l = strcspn(et, "\r\n");
        if (l <= ZB_LIB_ETAG_MAX) {
            memcpy(etag_out, et, l);
            etag_out[l] = 0;
        }
    }
    body += 4;
    *len = got - (body - buf);
    if (*len > cap)
        *len = cap + 1;
    else if (*len && (*out = zb_malloc(*len + 1))) {
        memcpy(*out, body, *len);
        (*out)[*len] = 0;
    }
    free(buf);
    return status;
}
#else
static esp_err_t http_evt(esp_http_client_event_t *e)
{
    if (e->event_id == HTTP_EVENT_ON_HEADER && !strcasecmp(e->header_key, "ETag") && strlen(e->header_value) <= ZB_LIB_ETAG_MAX)
        strcpy((char *)e->user_data, e->header_value);
    return ESP_OK;
}
static int http_get(const char *url, const char *etag, char *etag_out, size_t cap, char **out, size_t *len)
{
    etag_out[0] = 0;
    *out = NULL;
    *len = 0;
    esp_http_client_config_t c = {.url = url, .timeout_ms = 10000, .crt_bundle_attach = esp_crt_bundle_attach, .buffer_size = 1024,
                                  .event_handler = http_evt, .user_data = etag_out};
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h)
        return -1;
    if (etag && etag[0])
        esp_http_client_set_header(h, "If-None-Match", etag);
    int status = -1;
    if (esp_http_client_open(h, 0) == ESP_OK) {
        int64_t cl = esp_http_client_fetch_headers(h);
        status = esp_http_client_get_status_code(h);
        if (cl > (int64_t)cap)
            *len = cap + 1;
        else if (status == 200) {
            size_t sz = cl > 0 ? (size_t)cl : cap, got = 0;
            char *b = zb_malloc(sz + 1);
            int k;
            while (b && got < sz && (k = esp_http_client_read(h, b + got, sz - got)) > 0)
                got += k;
            if (b && cl <= 0 && got == sz && esp_http_client_read(h, b, 1) > 0) // chunked body over cap
                got = cap + 1;
            if (b && got && got <= cap) {
                b[got] = 0;
                *out = b;
            } else
                zb_free(b);
            *len = got;
        }
    }
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return status;
}
#endif

// ------------------------------------------------------------------ cache files
static void path_of(uint32_t hash, char *out, size_t n)
{
    char hs[9];
    zb_lib_hash_str(hash, hs);
    snprintf(out, n, "%s/%s.json", L.root, hs);
}

// whole file into a new zb_malloc() buffer (NUL terminated) when it is 1..max bytes, else NULL
static char *file_load(const char *path, size_t max, int *n)
{
    struct stat st;
    if (stat(path, &st) || st.st_size <= 0 || (size_t)st.st_size > max)
        return NULL;
    FILE *f = fopen(path, "rb");
    char *b = f ? zb_malloc((size_t)st.st_size + 1) : NULL;
    size_t got = b ? fread(b, 1, (size_t)st.st_size, f) : 0;
    if (f)
        fclose(f);
    if (b && got != (size_t)st.st_size) {
        zb_free(b);
        b = NULL;
    }
    if (b)
        b[got] = 0;
    if (n)
        *n = b ? (int)got : 0;
    return b;
}

static bool file_write(const char *path, const char *buf, size_t len)
{
    char tmp[96];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return false;
    bool ok = fwrite(buf, 1, len, f) == len;
    ok = !fclose(f) && ok;
    if (ok) {
        remove(path);
        ok = !rename(tmp, path);
    }
    if (!ok)
        remove(tmp);
    return ok;
}

// ------------------------------------------------------------------ RAM table
static ram_ent_t *ram_find(uint32_t hash)
{
    for (int i = 0; i < RAM_MAX; i++)
        if (L.ram[i].d && L.ram[i].hash == hash)
            return &L.ram[i];
    return NULL;
}

static void unref(zb_desc_t *d) // lock held
{
    if (d->refs > 1)
        d->refs--;
    else
        zb_fmt_desc_free(d);
}

static void ram_put(uint32_t key, zb_desc_t *d)
{
    zb_mutex_lock(L.mtx);
    ram_ent_t *e = ram_find(key);
    if (!e)
        for (int i = 0; i < RAM_MAX && !e; i++)
            if (!L.ram[i].d)
                e = &L.ram[i];
    if (!e) { // full: drop an unreferenced one
        for (int i = 0; i < RAM_MAX && !e; i++)
            if (L.ram[i].d->refs == 1) {
                zb_fmt_desc_free(L.ram[i].d);
                L.ram[i].d = NULL;
                e = &L.ram[i];
            }
    }
    if (e) {
        if (e->d && e->d != d)
            unref(e->d);
        e->hash = key;
        e->d = d;
    } else
        zb_fmt_desc_free(d);
    zb_mutex_unlock(L.mtx);
}

// ------------------------------------------------------------------ ETag side files, v2 root, LRU eviction
static void side_path(const char *name, const char *ext, char *out, size_t n) { snprintf(out, n, "%s/%s%s", L.root, name, ext); }

static void etag_load(const char *path, char *out)
{
    char p[100];
    snprintf(p, sizeof(p), "%.80s.etag", path);
    char *b = file_load(p, ZB_LIB_ETAG_MAX, NULL);
    snprintf(out, ZB_LIB_ETAG_MAX + 1, "%s", b ? b : "");
    zb_free(b);
}
static void etag_save(const char *path, const char *et)
{
    char p[100];
    snprintf(p, sizeof(p), "%.80s.etag", path);
    if (et[0])
        file_write(p, et, strlen(et));
    else
        remove(p);
}
static void remove_cached(const char *path)
{
    remove(path);
    etag_save(path, "");
}

static void root_apply(const char *buf, size_t n, bool fresh)
{
    int schema = 0, cnt = 0;
    uint32_t *ix = zb_fmt_root_load(buf, n, &schema, &cnt);
    L.schema = schema;
    if (!ix) {
        if (schema > ZB_LIB_SCHEMA2)
            ZB_LOGW(TAG, "library schema %d > %d: incompatible, generic mode", schema, ZB_LIB_SCHEMA2);
        return;
    }
    zb_mutex_lock(L.mtx);
    zb_fmt_free(L.mroot);
    L.mroot = ix;
    L.mroot_n = cnt;
    zb_mutex_unlock(L.mtx);
    ZB_LOGI(TAG, "root: %d manufacturers (%s)", cnt, fresh ? "new" : "unchanged");
}

// GET v2/index.json (If-None-Match). New content -> each cached manufacturer file is revalidated once on next use.
static void root_refresh(void)
{
    char path[80], et[ZB_LIB_ETAG_MAX + 1], et_new[ZB_LIB_ETAG_MAX + 1], url[ZB_LIB_URL_MAX + 32];
    side_path("root", ".json", path, sizeof(path));
    etag_load(path, et);
    snprintf(url, sizeof(url), "%s/v2/index.json", L.url);
    size_t len = 0;
    char *b = NULL;
    int st = http_get(url, et, et_new, ZB_LIB_MAX_ROOT, &b, &len);
    L.reqs++;
    ZB_LOGI(TAG, "GET %s%s -> %d (%u B)", url, et[0] ? " (If-None-Match)" : "", st, (unsigned)len);
    L.index_due = now_s() + (st < 0 || st >= 500 ? 30 : ZB_LIB_INDEX_TTL_S);
    if (st == 200 && b) {
        L.cond = ZB_LIB_COND_OK;
        file_write(path, b, len);
        etag_save(path, et_new);
        L.reval_gen++;
        L.n_reval_done = 0;
        root_apply(b, len, true);
    } else {
        if (st == 304)
            L.cond = ZB_LIB_COND_OK;
        else if (st < 0 || st >= 500)
            L.cond = ZB_LIB_COND_ERROR;
        if (!L.mroot) { // 304 or offline: the cached copy
            zb_free(b);
            int n = 0;
            if ((b = file_load(path, ZB_LIB_MAX_ROOT, &n)))
                root_apply(b, n, false);
        }
    }
    zb_free(b);
}

// LRU over <hash>.json descriptions in the cache dir (atime = mtime, refreshed on use); pinned = joined devices
static void evict(void)
{
    static zb_lru_ent_t ents[ZB_LIB_MAX_FILES + 8];
    zb_lru_t lru;
    zb_lru_init(&lru, ents, ZB_LIB_MAX_FILES + 8);
    DIR *dir = opendir(L.root);
    if (!dir)
        return;
    struct dirent *de;
    char p[100];
    while ((de = readdir(dir))) {
        uint32_t h;
        char hs[9];
        size_t l = strlen(de->d_name);
        snprintf(hs, sizeof(hs), "%.8s", de->d_name);
        if (l != 13 || strcmp(de->d_name + 8, ".json") || zb_fmt_hash_parse(hs, &h))
            continue;
        snprintf(p, sizeof(p), "%s/%.13s", L.root, de->d_name);
        struct stat st;
        if (!stat(p, &st))
            zb_lru_upsert(&lru, h, st.st_size, (uint32_t)st.st_mtime);
    }
    closedir(dir);
    while (lru.n && (zb_lru_bytes(&lru) > ZB_LIB_MAX_BYTES || lru.n > ZB_LIB_MAX_FILES)) {
        int v = zb_lru_victim(&lru, L.keep, L.n_keep);
        if (v < 0)
            break;
        path_of(lru.e[v].hash, p, sizeof(p));
        ZB_LOGI(TAG, "evict %s (%lu B, cache %lu B)", p, (unsigned long)lru.e[v].size, (unsigned long)zb_lru_bytes(&lru));
        remove_cached(p);
        zb_lru_remove(&lru, v);
    }
}

// manufacturer files m_<hash>.json: at most ZB_LIB_MANUF_FILES, least recently used goes first
static void manuf_prune(void)
{
    for (;;) {
        DIR *dir = opendir(L.root);
        if (!dir)
            return;
        struct dirent *de;
        char p[100], old[100] = "";
        time_t oldest = 0;
        int n = 0;
        while ((de = readdir(dir))) {
            if (strncmp(de->d_name, "m_", 2) || strlen(de->d_name) != 15 || strcmp(de->d_name + 10, ".json"))
                continue;
            snprintf(p, sizeof(p), "%s/%.15s", L.root, de->d_name);
            struct stat st;
            if (stat(p, &st))
                continue;
            n++;
            if (!old[0] || st.st_mtime < oldest) {
                oldest = st.st_mtime;
                snprintf(old, sizeof(old), "%s", p);
            }
        }
        closedir(dir);
        if (n <= ZB_LIB_MANUF_FILES || !old[0])
            return;
        ZB_LOGI(TAG, "evict %s", old);
        remove_cached(old);
    }
}

static void touch_file(const char *path)
{
    struct utimbuf t = {.actime = time(NULL), .modtime = time(NULL)};
    utime(path, &t);
}

// ------------------------------------------------------------------ chain: manufacturer file -> description
// Level 2: v2/m/<fnv(lower(manuf))>.json -> content hash of model, else (any) of "" = any model of manuf;
// *model is set to the matched one. ESP_OK / NOT_FOUND (not listed, 404, filtered by the root) /
// INVALID_RESPONSE / ESP_FAIL (transport, retry).
static esp_err_t manuf_lookup(const char *manuf, const char **model, bool any, uint32_t *ch)
{
    uint32_t mh = zb_lib_manuf_hash(manuf);
    if (L.mroot && !zb_fmt_root_test(L.mroot, L.mroot_n, mh))
        return ESP_ERR_NOT_FOUND; // not in the root index: no request
    char hs[9], path[80], url[ZB_LIB_URL_MAX + 32], et[ZB_LIB_ETAG_MAX + 1] = "", et_new[ZB_LIB_ETAG_MAX + 1];
    zb_lib_hash_str(mh, hs);
    snprintf(path, sizeof(path), "%s/m_%s.json", L.root, hs);
    int n = 0;
    char *b = file_load(path, ZB_LIB_MAX_MANUF, &n);
    bool reval = L.reval_gen > 0; // once per root change, also not again right after a download
    for (int q = 0; reval && q < L.n_reval_done; q++)
        reval = L.reval_done[q] != mh;
    if (reval && L.n_reval_done < 64)
        L.reval_done[L.n_reval_done++] = mh;
    reval = reval && b;
    if (!b || reval) {
        if (reval)
            etag_load(path, et);
        snprintf(url, sizeof(url), "%s/v2/m/%s.json", L.url, hs);
        char *nb = NULL;
        size_t len = 0;
        int st = http_get(url, et, et_new, ZB_LIB_MAX_MANUF, &nb, &len);
        L.reqs++;
        ZB_LOGI(TAG, "GET %s%s -> %d (%u B)", url, et[0] ? " (If-None-Match)" : "", st, (unsigned)len);
        if (st < 0 || st >= 500) {
            L.cond = ZB_LIB_COND_ERROR;
            zb_free(nb);
            if (!b)
                return ESP_FAIL; // else offline: the cached copy is still good
        } else {
            L.cond = ZB_LIB_COND_OK;
            if (st == 404) {
                zb_free(b);
                zb_free(nb);
                remove_cached(path);
                return ESP_ERR_NOT_FOUND;
            }
            if (st == 200 && nb) {
                zb_free(b);
                b = nb;
                n = (int)len;
                file_write(path, b, n);
                etag_save(path, et_new);
                manuf_prune();
            } else {
                zb_free(nb);
                if (st != 304 && !b)
                    return ESP_ERR_INVALID_RESPONSE;
            }
        }
    } else
        touch_file(path);
    int r = zb_fmt_manuf_find(b, n, manuf, *model, ch);
    if (r == ZB_FMT_E_MISMATCH && any && (*model)[0] && (r = zb_fmt_manuf_find(b, n, manuf, "", ch)) == ZB_FMT_OK)
        *model = "";
    zb_free(b);
    if (r == ZB_FMT_E_JSON) {
        remove_cached(path);
        return ESP_ERR_INVALID_RESPONSE;
    }
    return r == ZB_FMT_OK ? ESP_OK : ESP_ERR_NOT_FOUND;
}

// Level 3: v2/d/<ch>.json, content-addressed (never changes): cached as <hash of manuf+model>.json, the side
// file holds "c<ch>"; another ch in the manufacturer file = new content -> download.
static esp_err_t desc_get(job_t *j, const char *manuf, const char *model, uint32_t ch)
{
    char path[80], url[ZB_LIB_URL_MAX + 32], side[ZB_LIB_ETAG_MAX + 1], want[12], hs[9], et_new[ZB_LIB_ETAG_MAX + 1];
    path_of(zb_lib_hash(manuf, model), path, sizeof(path));
    zb_lib_hash_str(ch, hs);
    snprintf(want, sizeof(want), "c%s", hs);
    etag_load(path, side);
    int n = 0;
    char *b = strcmp(side, want) ? NULL : file_load(path, ZB_LIB_MAX_DESC, &n);
    bool cached = b != NULL;
    if (!b) {
        size_t len = 0;
        snprintf(url, sizeof(url), "%s/v2/d/%s.json", L.url, hs);
        int st = http_get(url, NULL, et_new, ZB_LIB_MAX_DESC, &b, &len);
        L.reqs++;
        ZB_LOGI(TAG, "GET %s -> %d (%u B)", url, st, (unsigned)len);
        if (st < 0 || st >= 500) {
            L.cond = ZB_LIB_COND_ERROR;
            zb_free(b);
            return ESP_FAIL;
        }
        L.cond = ZB_LIB_COND_OK;
        if (st != 200 || !b || zb_lib_text_hash(b, len) != ch) { // 404 = library inconsistent, hash = integrity
            zb_free(b);
            return ESP_ERR_INVALID_RESPONSE;
        }
        n = (int)len;
    }
    int err = 0;
    zb_desc_t *d = zb_fmt_desc_parse(b, n, manuf, model, &err);
    if (!d) {
        ZB_LOGW(TAG, "%s: parse error %d", path, err);
        if (cached)
            remove_cached(path);
        zb_free(b);
        return ESP_ERR_INVALID_RESPONSE;
    }
    if (!cached) {
        if (!file_write(path, b, n))
            ZB_LOGW(TAG, "cache write %s failed", path);
        etag_save(path, want);
        evict();
    } else
        touch_file(path);
    zb_free(b);
    ZB_LOGI(TAG, "%08lx: %s \"%s\" (%s) via %s/%s", (unsigned long)j->hash, cached ? "cache" : "downloaded", d->text, d->vendor,
            manuf[0] ? manuf : "*", model[0] ? model : "*");
    ram_put(j->hash, d);
    return ESP_OK;
}

// ------------------------------------------------------------------ one job
// Lookup order as homed: exact (manuf, model), manuf with any model, model with any manufacturer.
// Returns ESP_OK / NOT_FOUND / INVALID_RESPONSE (final) or ESP_FAIL (transport, retry).
static esp_err_t fetch(job_t *j)
{
    if (j->hash != zb_lib_hash(j->manuf, j->model) || (!j->manuf[0] && !j->model[0]))
        return ESP_ERR_NOT_FOUND; // only a hash: the chain needs the names
    // one manufacturer file answers (manuf, model) and (manuf, any); then the group "" answers (any, model)
    const char *im[2] = {j->manuf, ""};
    int nc = j->manuf[0] && j->model[0] ? 2 : 1;
    esp_err_t res = ESP_ERR_NOT_FOUND;
    for (int i = 0; i < nc; i++) {
        uint32_t ch;
        const char *model = j->model;
        esp_err_t r = manuf_lookup(im[i], &model, i == 0, &ch);
        if (r == ESP_OK)
            r = desc_get(j, im[i], model, ch);
        if (r == ESP_OK || r == ESP_FAIL)
            return r;
        if (r != ESP_ERR_NOT_FOUND)
            res = r;
    }
    return res;
}

static void done(uint32_t hash, esp_err_t r)
{
    const zb_desc_t *d = NULL;
    if (r == ESP_OK)
        d = zb_lib_get(hash);
    if (L.cfg.on_done)
        L.cfg.on_done(hash, r, d, L.cfg.ctx);
    if (d)
        zb_lib_release(d);
}

static void lib_task(void *arg)
{
    (void)arg;
    uint32_t last_req = 0;
    // no work buffer: every level allocates exactly its file (root ~5 KB, manufacturer < 12 KB, description) and frees it
    L.index_due = now_s();
    while (L.run) {
        zb_sem_take(L.wake, 1000);
        if (L.url[0] && (int32_t)(now_s() - L.index_due) >= 0)
            root_refresh();
        for (;;) {
            job_t j;
            int idx = -1;
            uint32_t now = now_s();
            zb_mutex_lock(L.mtx);
            for (int i = 0; i < JOBS; i++)
                if (L.jobs[i].hash && (int32_t)(now - L.jobs[i].due) >= 0) {
                    idx = i;
                    j = L.jobs[i];
                    break;
                }
            zb_mutex_unlock(L.mtx);
            if (idx < 0)
                break;
            esp_err_t r;
            if (!L.url[0]) // no library URL = generic mode only (D5), even when a file is cached
                r = ESP_ERR_INVALID_STATE;
            else if (ram_find(j.hash))
                r = ESP_OK;
            else if (zb_neg_has(&L.neg, j.hash, now))
                r = ESP_ERR_NOT_FOUND;
            else {
                if (zb_ms() - last_req < ZB_LIB_REQ_GAP_S * 1000u)
                    zb_sleep(ZB_LIB_REQ_GAP_S * 1000u);
                last_req = zb_ms();
                if (L.schema > ZB_LIB_SCHEMA2)
                    r = ESP_ERR_NOT_SUPPORTED;
                else
                    r = fetch(&j);
            }
            zb_mutex_lock(L.mtx);
            if (r == ESP_FAIL || r == ESP_ERR_NO_MEM) {
                L.jobs[idx].fails++;
                L.jobs[idx].due = now + zb_fmt_backoff_s(L.jobs[idx].fails);
            } else
                L.jobs[idx].hash = 0;
            if (r == ESP_ERR_NOT_FOUND)
                zb_neg_add(&L.neg, j.hash, now);
            zb_mutex_unlock(L.mtx);
            if (r != ESP_OK && r != ESP_ERR_NOT_FOUND)
                ZB_LOGW(TAG, "%08lx: %s", (unsigned long)j.hash, esp_err_to_name(r));
            done(j.hash, r);
        }
    }
    zb_task_exit();
}

// ------------------------------------------------------------------ API
esp_err_t zb_lib_init(const zb_lib_cfg_t *cfg)
{
    if (L.run)
        return ESP_ERR_INVALID_STATE;
    L.cfg = *cfg;
    snprintf(L.url, sizeof(L.url), "%s", cfg->url ? cfg->url : "");
    size_t ul = strlen(L.url);
    while (ul && L.url[ul - 1] == '/')
        L.url[--ul] = 0;
    snprintf(L.root, sizeof(L.root), "%s", cfg->root ? cfg->root : ZB_LIB_CACHE_DIR);
    for (char *p = L.root + 1; *p; p++) // mkdir -p
        if (*p == '/') {
            *p = 0;
            mkdir(L.root, 0755);
            *p = '/';
        }
    mkdir(L.root, 0755);
    char old[96]; // v1 index of older firmware
    snprintf(old, sizeof(old), "%s/index.json", L.root);
    remove_cached(old);
    zb_neg_init(&L.neg, L.neg_st, NEG_MAX);
    L.mtx = zb_mutex_new();
    L.wake = zb_sem_new();
    L.cond = L.url[0] ? ZB_LIB_COND_OK : ZB_LIB_COND_OFF;
    L.run = true;
    ZB_LOGI(TAG, "url \"%s\", cache %s", L.url, L.root);
    if (!zb_task("zb_lib", lib_task, NULL, 6144, 3)) {
        L.run = false;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void zb_lib_set_url(const char *url)
{
    zb_mutex_lock(L.mtx);
    snprintf(L.url, sizeof(L.url), "%s", url ? url : "");
    zb_neg_clear(&L.neg);
    L.index_due = now_s();
    L.cond = L.url[0] ? ZB_LIB_COND_OK : ZB_LIB_COND_OFF;
    zb_mutex_unlock(L.mtx);
}

void zb_lib_keep(const uint32_t *hashes, size_t n)
{
    zb_mutex_lock(L.mtx);
    L.n_keep = n > ZB_LIB_KEEP_MAX ? ZB_LIB_KEEP_MAX : n;
    memcpy(L.keep, hashes, L.n_keep * sizeof(uint32_t));
    zb_mutex_unlock(L.mtx);
}

void zb_lib_status(zb_lib_stat_t *st)
{
    memset(st, 0, sizeof(*st));
    st->cond = L.cond;
    st->schema = L.schema ? L.schema : ZB_LIB_SCHEMA2;
    st->reqs = L.reqs;
    st->neg = L.neg.n;
    for (int i = 0; i < RAM_MAX; i++)
        st->cached += L.ram[i].d != NULL;
}

esp_err_t zb_lib_request(uint32_t hash, const char *manuf, const char *model)
{
    if (!L.run)
        return ESP_ERR_INVALID_STATE;
    zb_mutex_lock(L.mtx);
    int free_i = -1;
    for (int i = 0; i < JOBS; i++) {
        if (L.jobs[i].hash == hash) {
            zb_mutex_unlock(L.mtx);
            return ESP_OK;
        }
        if (!L.jobs[i].hash && free_i < 0)
            free_i = i;
    }
    if (free_i < 0) {
        zb_mutex_unlock(L.mtx);
        return ESP_ERR_NO_MEM;
    }
    job_t *j = &L.jobs[free_i];
    memset(j, 0, sizeof(*j));
    snprintf(j->manuf, sizeof(j->manuf), "%s", manuf ? manuf : "");
    snprintf(j->model, sizeof(j->model), "%s", model ? model : "");
    j->due = now_s();
    j->hash = hash;
    zb_mutex_unlock(L.mtx);
    zb_sem_give(L.wake);
    return ESP_OK;
}

const zb_desc_t *zb_lib_get(uint32_t hash)
{
    if (!L.mtx)
        return NULL;
    zb_mutex_lock(L.mtx);
    ram_ent_t *e = ram_find(hash);
    zb_desc_t *d = e ? e->d : NULL;
    if (d)
        d->refs++;
    zb_mutex_unlock(L.mtx);
    return d;
}

void zb_lib_release(const zb_desc_t *cd)
{
    if (!cd)
        return;
    zb_mutex_lock(L.mtx);
    unref((zb_desc_t *)cd);
    zb_mutex_unlock(L.mtx);
}
