// Device library client (stage 1 PoC): zb_lib task, HTTP GET <libUrl>/v1/<hash>.json, file cache, RAM table,
// negative cache, retry with backoff. docs/ZIGBEE_INTERFACES.md §3.3.
// PoC limits (stage 2): no LRU eviction, no ETag revalidation (a cached file is used as-is), no index.json.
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
    uint32_t *index; // sorted hashes of index.json, NULL = unknown (no filtering)
    int index_n, schema;
    uint32_t index_due, reval_gen, reval_done[64];
    int n_reval_done;
    uint32_t keep[ZB_LIB_KEEP_MAX];
    size_t n_keep;
} L;

static uint32_t now_s(void) { return zb_ms() / 1000u; }

// ------------------------------------------------------------------ HTTP (body into buf, returns status or <0)
#ifdef ZB_HOST
static int http_get(const char *url, const char *etag, char *etag_out, char *buf, size_t cap, size_t *len)
{
    char host[64] = "", path[160] = "/";
    int port = 80;
    etag_out[0] = 0;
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
    size_t got = 0;
    ssize_t k;
    while (got < cap - 1 && (k = read(s, buf + got, cap - 1 - got)) > 0)
        got += k;
    close(s);
    buf[got] = 0;
    int status = 0;
    if (sscanf(buf, "HTTP/%*s %d", &status) != 1)
        return -1;
    char *body = strstr(buf, "\r\n\r\n");
    if (!body)
        return -1;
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
    memmove(buf, body, *len + 1);
    return status;
}
#else
static esp_err_t http_evt(esp_http_client_event_t *e)
{
    if (e->event_id == HTTP_EVENT_ON_HEADER && !strcasecmp(e->header_key, "ETag") && strlen(e->header_value) <= ZB_LIB_ETAG_MAX)
        strcpy((char *)e->user_data, e->header_value);
    return ESP_OK;
}
static int http_get(const char *url, const char *etag, char *etag_out, char *buf, size_t cap, size_t *len)
{
    etag_out[0] = 0;
    esp_http_client_config_t c = {.url = url, .timeout_ms = 10000, .crt_bundle_attach = esp_crt_bundle_attach, .buffer_size = 1024,
                                  .event_handler = http_evt, .user_data = etag_out};
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h)
        return -1;
    if (etag && etag[0])
        esp_http_client_set_header(h, "If-None-Match", etag);
    int status = -1;
    *len = 0;
    if (esp_http_client_open(h, 0) == ESP_OK) {
        esp_http_client_fetch_headers(h);
        status = esp_http_client_get_status_code(h);
        size_t got = 0;
        int k;
        while (got < cap - 1 && (k = esp_http_client_read(h, buf + got, cap - 1 - got)) > 0)
            got += k;
        buf[got] = 0;
        *len = got;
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

static int file_read(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return -1;
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = 0;
    return (int)n;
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

// ------------------------------------------------------------------ ETag side files, index, LRU eviction
static void side_path(const char *name, const char *ext, char *out, size_t n) { snprintf(out, n, "%s/%s%s", L.root, name, ext); }

static void etag_load(const char *path, char *out)
{
    char p[100];
    snprintf(p, sizeof(p), "%.80s.etag", path);
    if (file_read(p, out, ZB_LIB_ETAG_MAX + 1) <= 0)
        out[0] = 0;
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

static bool in_index(uint32_t h) { return !L.index || zb_fmt_index_test(L.index, L.index_n, h); }

static void index_apply(const char *buf, size_t n, bool fresh)
{
    int schema = 0, cnt = 0;
    uint32_t *ix = zb_fmt_index_load(buf, n, &schema, &cnt);
    if (!ix) {
        L.schema = schema;
        if (schema > ZB_LIB_SCHEMA)
            ZB_LOGW(TAG, "index schema %d > %d: library incompatible, generic mode", schema, ZB_LIB_SCHEMA);
        return;
    }
    zb_mutex_lock(L.mtx);
    if (L.index)
        zb_fmt_free(L.index);
    L.index = ix;
    L.index_n = cnt;
    L.schema = schema;
    zb_mutex_unlock(L.mtx);
    ZB_LOGI(TAG, "index: %d descriptions (%s)", cnt, fresh ? "new" : "unchanged");
}

// GET index.json (If-None-Match). New content -> cached descriptions are revalidated on next use.
static void index_refresh(char *buf)
{
    char path[80], et[ZB_LIB_ETAG_MAX + 1], et_new[ZB_LIB_ETAG_MAX + 1], url[ZB_LIB_URL_MAX + 32];
    side_path("index", ".json", path, sizeof(path));
    etag_load(path, et);
    snprintf(url, sizeof(url), "%s/v1/index.json", L.url);
    size_t len = 0;
    int st = http_get(url, et, et_new, buf, ZB_LIB_MAX_INDEX, &len);
    L.reqs++;
    ZB_LOGI(TAG, "GET %s -> %d (%u B)", url, st, (unsigned)len);
    L.index_due = now_s() + (st < 0 || st >= 500 ? 30 : ZB_LIB_INDEX_TTL_S);
    if (st == 200 && len < ZB_LIB_MAX_INDEX) {
        L.cond = ZB_LIB_COND_OK;
        file_write(path, buf, len);
        etag_save(path, et_new);
        L.reval_gen++; // cached files: one conditional GET each
        L.n_reval_done = 0;
        index_apply(buf, len, true);
        return;
    }
    if (st == 304)
        L.cond = ZB_LIB_COND_OK;
    else if (st < 0 || st >= 500)
        L.cond = ZB_LIB_COND_ERROR;
    if (!L.index) { // 304 or offline: use the cached copy
        int n = file_read(path, buf, ZB_LIB_MAX_INDEX);
        if (n > 0)
            index_apply(buf, n, false);
    }
}

// LRU over <hash>.json in the cache dir (atime = mtime, refreshed on use); pinned = joined devices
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
        remove(p);
        strcat(p, ".etag");
        remove(p);
        zb_lru_remove(&lru, v);
    }
}

static void touch_file(const char *path)
{
    struct utimbuf t = {.actime = time(NULL), .modtime = time(NULL)};
    utime(path, &t);
}

// ------------------------------------------------------------------ one job
// Returns ESP_OK / NOT_FOUND / INVALID_RESPONSE (final) or ESP_FAIL (transport, retry).
static esp_err_t fetch(job_t *j, char *buf)
{
    uint32_t cand[3];
    int nc = zb_fmt_candidates(j->manuf, j->model, cand);
    if (j->hash != cand[0]) { // caller gave only a hash
        cand[0] = j->hash;
        nc = 1;
    }
    char path[80], url[ZB_LIB_URL_MAX + 32], et[ZB_LIB_ETAG_MAX + 1], et_new[ZB_LIB_ETAG_MAX + 1];
    esp_err_t res = ESP_ERR_NOT_FOUND;
    // pass 0: cached candidates (revalidated with If-None-Match once after an index change);
    // pass 1: download in lookup order, only hashes listed in index.json
    for (int k = 0; k < 2 * nc; k++) {
        int i = k % nc, err = 0;
        bool net = k >= nc;
        path_of(cand[i], path, sizeof(path));
        int n = net ? 0 : file_read(path, buf, ZB_LIB_MAX_DESC + 1);
        bool cached = n > 0;
        if (!net && !cached)
            continue;
        if (net && !in_index(cand[i]))
            continue;
        bool reval = cached && L.url[0] && L.reval_gen > 0;
        for (int q = 0; reval && q < L.n_reval_done; q++)
            reval = L.reval_done[q] != cand[i];
        if (reval && L.n_reval_done < 64)
            L.reval_done[L.n_reval_done++] = cand[i];
        if (!cached || reval) {
            char hs[9];
            zb_lib_hash_str(cand[i], hs);
            size_t len = 0;
            et[0] = 0;
            if (reval)
                etag_load(path, et);
            snprintf(url, sizeof(url), "%s/v1/%s.json", L.url, hs);
            int st = http_get(url, et, et_new, buf, ZB_LIB_MAX_DESC + 512, &len);
            L.reqs++;
            ZB_LOGI(TAG, "GET %s%s -> %d (%u B)", url, et[0] ? " (If-None-Match)" : "", st, (unsigned)len);
            if (st < 0 || st >= 500) {
                L.cond = ZB_LIB_COND_ERROR;
                if (reval) { // offline: the cached copy is still good
                    n = file_read(path, buf, ZB_LIB_MAX_DESC + 1);
                } else {
                    res = ESP_FAIL;
                    break;
                }
            } else {
                L.cond = ZB_LIB_COND_OK;
                if (st == 304) {
                    n = file_read(path, buf, ZB_LIB_MAX_DESC + 1);
                } else if (st == 404) {
                    if (cached)
                        remove(path);
                    continue;
                } else if (st != 200 || len > ZB_LIB_MAX_DESC) {
                    res = ESP_ERR_INVALID_RESPONSE;
                    continue;
                } else {
                    n = (int)len;
                    cached = false; // new content: write below
                    etag_save(path, et_new);
                }
            }
        }
        zb_desc_t *d = zb_fmt_desc_parse(buf, n, i == 0 ? j->manuf : NULL, i == 0 ? j->model : NULL, &err);
        if (!d) {
            ZB_LOGW(TAG, "%s: parse error %d", path, err);
            if (cached)
                remove(path);
            res = err == ZB_FMT_E_MISMATCH ? ESP_ERR_NOT_FOUND : ESP_ERR_INVALID_RESPONSE;
            continue;
        }
        if (!cached) {
            if (!file_write(path, buf, n))
                ZB_LOGW(TAG, "cache write %s failed", path);
            evict();
        } else
            touch_file(path);
        ZB_LOGI(TAG, "%08lx: %s \"%s\" (%s)", (unsigned long)j->hash, cached ? "cache" : "downloaded", d->text, d->vendor);
        ram_put(j->hash, d);
        res = ESP_OK;
        break;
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
    char *buf = NULL; // 64 KB work buffer only while a refresh/fetch runs (internal heap on ESP32 without PSRAM)
    L.index_due = now_s();
    while (L.run) {
        if (buf) {
            zb_free(buf);
            buf = NULL;
        }
        zb_sem_take(L.wake, 1000);
        if (L.url[0] && (int32_t)(now_s() - L.index_due) >= 0) {
            buf = zb_malloc(ZB_LIB_MAX_INDEX + 512);
            if (buf)
                index_refresh(buf);
            else
                L.index_due = now_s() + 300;
        }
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
                if (L.schema > ZB_LIB_SCHEMA)
                    r = ESP_ERR_NOT_SUPPORTED;
                else if (!buf && !(buf = zb_malloc(ZB_LIB_MAX_DESC + 512))) // a description needs less than the index
                    r = ESP_ERR_NO_MEM;
                else
                    r = fetch(&j, buf);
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
    zb_free(buf);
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
    st->schema = L.schema ? L.schema : ZB_LIB_SCHEMA;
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
