#include "sdkconfig.h"
#if CONFIG_XZG_ZIGBEE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/param.h>
#include "zbota_api.h"
#include "zb_ota.h"
#include "access.h"
#include "events.h"
#include "zb_core.h"
#include "esp_littlefs.h"
#include "xzg_parts.h"
#include "esp_log.h"
#include "esp_timer.h"

// Project side of the Zigbee end-device OTA (docs/ZIGBEE_OTA_PLAN.md 5.2, 7). One image file at a time:
// /persist/zbota/<ieee16hex>.part while uploading, .ota when complete. The OTA server itself is in the component.

#define TAG "zbota"
#define DIR_PATH XZG_PERSIST_BASE "/zbota"
#define CHUNK_MAX 32768
#define FS_MARGIN (96 * 1024) // persist also holds the Zigbee DB: keep room for its growth + LittleFS metadata
#define DONE_KEEP_MS 120000 // no keep/delete this long after DONE -> the file is deleted

static const char *const STATE_NAME[] = {"idle", "querying", "wait_query", "transfer", "verify", "done", "failed", "cancelled"};

// the single file slot (written by the httpd task + the esp_timer task, read by the core task hook)
static struct
{
    uint64_t ieee;   // owner of the slot, 0 = empty
    bool present;    // complete .ota exists
    bool parsed;     // header valid
    zb_ota_hdr_t h;  // cached header
    uint32_t size;
    int8_t keep;     // -1 not asked, 0 / 1 answered
    bool done_wait;  // DONE, waiting for keep/delete (auto-delete timer armed); survives the post-DONE re-query
} s_f;
static esp_timer_handle_t s_done_tmr;

static void path_of(uint64_t ieee, const char *ext, char *out, size_t n)
{
    char id[17];
    zb_ieee_str(ieee, id);
    snprintf(out, n, DIR_PATH "/%s.%s", id, ext);
}

static bool busy(const zb_ota_status_t *s)
{
    return s->state == ZB_OTA_WAIT_QUERY || s->state == ZB_OTA_TRANSFER || s->state == ZB_OTA_VERIFY;
}

static void clean_dir(bool only_part)
{
    DIR *d = opendir(DIR_PATH);
    if (!d) return;
    struct dirent *e;
    char p[sizeof(DIR_PATH) + 264];
    while ((e = readdir(d)))
    {
        size_t l = strlen(e->d_name);
        if (l < 5 || e->d_name[0] == '.') continue;
        if (only_part && strcmp(e->d_name + l - 5, ".part")) continue;
        snprintf(p, sizeof(p), DIR_PATH "/%s", e->d_name);
        unlink(p);
    }
    closedir(d);
}

static void slot_clear(void)
{
    memset(&s_f, 0, sizeof(s_f));
    s_f.keep = -1;
}

// file / dev match (plan 5.2): wildcard 0xFFFF; unknown device -> no verdict (match stays false, why empty)
static bool match_of(uint64_t ieee, const zb_ota_status_t *st, const char **why)
{
    *why = "";
    if (!s_f.present || !s_f.parsed || s_f.ieee != ieee)
    {
        *why = "bad_header";
        return false;
    }
    if (s_f.h.total_size != s_f.size)
    {
        *why = "bad_header";
        return false;
    }
    if (s_f.h.has_dst && s_f.h.dst_ieee != ieee)
    {
        *why = "dst";
        return false;
    }
    if (!st || st->ieee != ieee || !st->dev_known) return false;
    if (s_f.h.manuf != 0xFFFF && s_f.h.manuf != st->dev_manuf)
    {
        *why = "manuf";
        return false;
    }
    if (s_f.h.img_type != 0xFFFF && s_f.h.img_type != st->dev_img_type)
    {
        *why = "type";
        return false;
    }
    if (s_f.h.file_ver == st->dev_file_ver) *why = "same_ver"; // informational, still a match
    return true;
}

// status / SSE payload (same shape); returns bytes written
static int status_json(uint64_t ieee, const zb_ota_status_t *st, char *b, size_t n)
{
    char id[17], str[34];
    zb_ieee_str(ieee, id);
    bool mine = st->ieee == ieee;
    // the component re-queries the device 60 s after DONE (state goes querying/idle): keep showing "done" until keep/delete
    const char *sn = STATE_NAME[mine ? st->state : ZB_OTA_IDLE];
    if (s_f.done_wait && s_f.ieee == ieee && (!mine || st->state <= ZB_OTA_QUERYING)) sn = "done";
    int w = snprintf(b, n, "{\"ieee\":\"%s\",\"state\":\"%s\",\"pct\":%u,\"off\":%u,\"total\":%u,\"zcl\":%u,"
                     "\"block_size\":%u,\"block_period_ms\":%u,\"bytes_per_s\":%u,\"eta_s\":%u,", id,
                     sn, mine ? st->pct : 0, mine ? (unsigned)st->offset : 0,
                     mine ? (unsigned)st->total : 0, mine ? st->zcl_status : 0, mine ? st->block_size : 0,
                     mine ? st->block_period_ms : 0, mine ? (unsigned)st->bytes_per_s : 0, mine ? (unsigned)st->eta_s : 0);
    if (mine && st->dev_known)
        w += snprintf(b + w, n - w, "\"dev\":{\"known\":true,\"manuf\":%u,\"type\":%u,\"ver\":%u,\"upg\":%u},", st->dev_manuf,
                      st->dev_img_type, (unsigned)st->dev_file_ver, st->dev_upg_status);
    else
        w += snprintf(b + w, n - w, "\"dev\":{\"known\":false},");
    bool here = s_f.present && s_f.ieee == ieee;
    if (here && s_f.parsed)
    {
        const char *why;
        bool m = match_of(ieee, mine ? st : NULL, &why);
        size_t i = 0;
        for (; i < 32 && s_f.h.hdr_str[i]; i++)
        {
            unsigned char c = s_f.h.hdr_str[i];
            str[i] = (c < 0x20 || c > 0x7e || c == '"' || c == '\\') ? '_' : c;
        }
        str[i] = 0;
        w += snprintf(b + w, n - w,
                      "\"file\":{\"present\":true,\"manuf\":%u,\"type\":%u,\"ver\":%u,\"size\":%u,\"stack\":%u,\"str\":\"%s\","
                      "\"match\":%s,\"why\":\"%s\"},",
                      s_f.h.manuf, s_f.h.img_type, (unsigned)s_f.h.file_ver, (unsigned)s_f.size, s_f.h.stack_ver, str,
                      m ? "true" : "false", why);
    }
    else
        w += snprintf(b + w, n - w, "\"file\":{\"present\":%s%s},", here ? "true" : "false",
                      here ? ",\"match\":false,\"why\":\"bad_header\"" : "");
    w += snprintf(b + w, n - w, "\"keep\":%s}", !here || s_f.keep < 0 ? "null" : s_f.keep ? "true" : "false");
    return w < (int)n ? w : (int)n - 1;
}

static void send_event(uint64_t ieee, const zb_ota_status_t *st)
{
    char b[640];
    status_json(ieee, st, b, sizeof(b));
    events_send("zb_ota", b);
}

static void done_timeout(void *arg)
{
    (void)arg;
    if (s_f.present && s_f.keep < 0)
    {
        char p[sizeof(DIR_PATH) + 32];
        path_of(s_f.ieee, "ota", p, sizeof(p));
        unlink(p);
        uint64_t ieee = s_f.ieee;
        ESP_LOGI(TAG, "no keep/delete after DONE: file removed");
        slot_clear();
        zb_ota_status_t st = {0};
        send_event(ieee, &st);
    }
}

// component hook (core task): copy + events_send only, never blocks
void zb_hook_ota(const zb_ota_status_t *s)
{
    if (!s || !s->ieee) return;
    if (s->state == ZB_OTA_DONE && s_f.present && s_f.ieee == s->ieee)
    {
        s_f.keep = -1;
        s_f.done_wait = true;
        if (s_done_tmr)
        {
            esp_timer_stop(s_done_tmr);
            esp_timer_start_once(s_done_tmr, (uint64_t)DONE_KEEP_MS * 1000);
        }
    }
    else if (s->state >= ZB_OTA_WAIT_QUERY && s->state <= ZB_OTA_VERIFY)
    {
        // a new session: forget the pending keep/delete question. NOT on querying/idle: the component's own
        // re-query 60 s after DONE used to stop the auto-delete timer (file then stayed forever, keep never asked)
        s_f.done_wait = false;
        if (s_done_tmr) esp_timer_stop(s_done_tmr);
    }
    send_event(s->ieee, s);
}

/* ---------- HTTP ---------- */

static esp_err_t reply(httpd_req_t *r, const char *status, const char *body)
{
    httpd_resp_set_status(r, status);
    httpd_resp_set_type(r, "application/json");
    return httpd_resp_sendstr(r, body);
}
static esp_err_t ok(httpd_req_t *r) { return reply(r, "200 OK", "{\"ok\":true}"); }
static esp_err_t err(httpd_req_t *r, const char *status, const char *msg)
{
    char b[96];
    snprintf(b, sizeof(b), "{\"ok\":false,\"error\":\"%s\"}", msg);
    return reply(r, status, b);
}

static bool qparam(httpd_req_t *r, const char *key, char *out, size_t n)
{
    char q[96];
    if (httpd_req_get_url_query_str(r, q, sizeof(q)) != ESP_OK) return false;
    return httpd_query_key_value(q, key, out, n) == ESP_OK;
}
static bool qieee(httpd_req_t *r, uint64_t *ieee)
{
    char v[24];
    return qparam(r, "ieee", v, sizeof(v)) && strlen(v) == 16 && zb_ieee_parse(v, ieee) && *ieee;
}
static bool qnum(httpd_req_t *r, const char *key, uint32_t *out)
{
    char v[16];
    if (!qparam(r, key, v, sizeof(v)) || !*v) return false;
    char *e;
    unsigned long x = strtoul(v, &e, 10);
    if (*e) return false;
    *out = x;
    return true;
}

static esp_err_t h_query(httpd_req_t *r)
{
    uint64_t ieee;
    if (!qieee(r, &ieee)) return err(r, "400 Bad Request", "ieee");
    if (!zb_dev_find(ieee)) return err(r, "404 Not Found", "device");
    return zb_ota_query(ieee) == ESP_OK ? ok(r) : err(r, "500 Internal Server Error", "query");
}

static esp_err_t h_status(httpd_req_t *r)
{
    uint64_t ieee;
    if (!qieee(r, &ieee)) return err(r, "400 Bad Request", "ieee");
    zb_ota_status_t st;
    zb_ota_get(&st);
    char b[640];
    status_json(ieee, &st, b, sizeof(b));
    return reply(r, "200 OK", b);
}

static esp_err_t h_upload(httpd_req_t *r)
{
    uint64_t ieee;
    uint32_t off, total;
    if (!qieee(r, &ieee) || !qnum(r, "off", &off) || !qnum(r, "total", &total) || total < 56 || total > 0x1000000)
        return err(r, "400 Bad Request", "params");
    size_t len = r->content_len;
    if (len == 0 || len > CHUNK_MAX || off + len > total) return err(r, "400 Bad Request", "length");
    zb_ota_status_t st;
    zb_ota_get(&st);
    if (busy(&st)) return err(r, "423 Locked", "ota running");
    char pp[sizeof(DIR_PATH) + 32];
    path_of(ieee, "part", pp, sizeof(pp));
    FILE *f;
    if (off == 0)
    {
        size_t tot = 0, used = 0;
        size_t old = s_f.present ? s_f.size : 0; // single slot: the old file is deleted by this upload
        if (esp_littlefs_info(XZG_PART_PERSIST, &tot, &used) != ESP_OK || (size_t)total + FS_MARGIN > tot - used + old)
            return err(r, "413 Payload Too Large", "not enough free space in persist (4 MB boards: only small images fit)");
        mkdir(DIR_PATH, 0775);
        clean_dir(false); // single slot: a new upload deletes the old file
        slot_clear();
        if (s_done_tmr) esp_timer_stop(s_done_tmr);
        f = fopen(pp, "wb");
    }
    else
    {
        struct stat sb;
        if (stat(pp, &sb) != 0 || (uint32_t)sb.st_size != off) return err(r, "409 Conflict", "offset");
        f = fopen(pp, "ab");
    }
    if (!f) return err(r, "500 Internal Server Error", "open");
    uint8_t buf[1024];
    uint8_t first[69];
    size_t got = 0, fn = 0;
    bool wr_err = false;
    while (got < len)
    {
        int n = httpd_req_recv(r, (char *)buf, MIN(sizeof(buf), len - got));
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0)
        {
            wr_err = true;
            break;
        }
        if (off == 0 && fn < sizeof(first))
        {
            size_t c = MIN((size_t)n, sizeof(first) - fn);
            memcpy(first + fn, buf, c);
            fn += c;
        }
        if (fwrite(buf, 1, n, f) != (size_t)n) wr_err = true;
        got += n;
        if (wr_err) break;
    }
    fclose(f);
    if (wr_err)
    {
        unlink(pp);
        return err(r, "500 Internal Server Error", "write");
    }
    uint32_t next = off + len;
    if (next == total)
    {
        char op[sizeof(DIR_PATH) + 32];
        path_of(ieee, "ota", op, sizeof(op));
        if (rename(pp, op) != 0) return err(r, "500 Internal Server Error", "rename");
        if (off != 0) // header from the file (it was in an earlier chunk)
        {
            FILE *g = fopen(op, "rb");
            fn = g ? fread(first, 1, sizeof(first), g) : 0;
            if (g) fclose(g);
        }
        slot_clear();
        s_f.ieee = ieee;
        s_f.present = true;
        s_f.size = total;
        s_f.parsed = zb_ota_hdr_parse(first, fn, &s_f.h) == ESP_OK;
        zb_ota_get(&st);
        send_event(ieee, &st);
    }
    char b[48];
    snprintf(b, sizeof(b), "{\"ok\":true,\"off\":%u}", (unsigned)next);
    return reply(r, "200 OK", b);
}

static esp_err_t h_start(httpd_req_t *r)
{
    uint64_t ieee;
    if (!qieee(r, &ieee)) return err(r, "400 Bad Request", "ieee");
    char fv[4] = "0";
    qparam(r, "force", fv, sizeof(fv));
    bool force = fv[0] == '1';
    if (!s_f.present || s_f.ieee != ieee) return err(r, "404 Not Found", "no file");
    zb_ota_status_t st;
    zb_ota_get(&st);
    if (busy(&st)) return err(r, "423 Locked", "ota running");
    const char *why;
    if (!match_of(ieee, &st, &why) && *why && strcmp(why, "same_ver") && !force) return err(r, "412 Precondition Failed", why);
    if (!s_f.parsed && !force) return err(r, "412 Precondition Failed", "bad_header");
    char p[sizeof(DIR_PATH) + 32];
    path_of(ieee, "ota", p, sizeof(p));
    s_f.keep = -1;
    s_f.done_wait = false;
    if (s_done_tmr) esp_timer_stop(s_done_tmr);
    esp_err_t e = zb_ota_start(ieee, p, force);
    if (e == ESP_OK) return ok(r);
    if (e == ESP_ERR_INVALID_VERSION) return err(r, "412 Precondition Failed", "mismatch");
    if (e == ESP_ERR_INVALID_STATE) return err(r, "423 Locked", "ota running");
    if (e == ESP_ERR_NOT_FOUND) return err(r, "404 Not Found", "no_file_or_device");
    if (e == ESP_ERR_INVALID_ARG) return err(r, "412 Precondition Failed", "bad_header");
    return err(r, "500 Internal Server Error", "start");
}

// POST /api/zbota/tune?block=<8..64>&period=<ms>: either parameter optional (kept as is), applies to the running session too
static esp_err_t h_tune(httpd_req_t *r)
{
    zb_ota_tuning_t t;
    zb_ota_get_tuning(&t);
    uint32_t v;
    if (qnum(r, "block", &v))
    {
        if (v < ZB_OTA_BLOCK_MIN || v > ZB_OTA_BLOCK_MAX) return err(r, "400 Bad Request", "block");
        t.block_size = v;
    }
    if (qnum(r, "period", &v))
    {
        if (v > 5000) return err(r, "400 Bad Request", "period");
        t.min_block_period_ms = v;
    }
    if (zb_ota_set_tuning(&t) != ESP_OK) return err(r, "400 Bad Request", "block");
    char b[64];
    snprintf(b, sizeof(b), "{\"ok\":true,\"block\":%u,\"period\":%u}", t.block_size, t.min_block_period_ms);
    return reply(r, "200 OK", b);
}

static esp_err_t h_cancel(httpd_req_t *r)
{
    return zb_ota_cancel() == ESP_OK ? ok(r) : err(r, "500 Internal Server Error", "cancel");
}

static esp_err_t h_delete(httpd_req_t *r)
{
    uint64_t ieee;
    if (!qieee(r, &ieee)) return err(r, "400 Bad Request", "ieee");
    zb_ota_status_t st;
    zb_ota_get(&st);
    if (busy(&st) && st.ieee == ieee) return err(r, "423 Locked", "ota running");
    char p[sizeof(DIR_PATH) + 32];
    path_of(ieee, "ota", p, sizeof(p));
    unlink(p);
    path_of(ieee, "part", p, sizeof(p));
    unlink(p);
    if (s_f.ieee == ieee)
    {
        if (s_done_tmr) esp_timer_stop(s_done_tmr);
        slot_clear();
    }
    zb_ota_get(&st);
    send_event(ieee, &st);
    return ok(r);
}

static esp_err_t h_keep(httpd_req_t *r)
{
    uint64_t ieee;
    if (!qieee(r, &ieee)) return err(r, "400 Bad Request", "ieee");
    if (!s_f.present || s_f.ieee != ieee) return err(r, "404 Not Found", "no file");
    s_f.keep = 1;
    s_f.done_wait = false;
    if (s_done_tmr) esp_timer_stop(s_done_tmr);
    zb_ota_status_t st;
    zb_ota_get(&st);
    send_event(ieee, &st);
    return ok(r);
}

esp_err_t zbota_api_register(httpd_handle_t server)
{
    mkdir(DIR_PATH, 0775);
    clean_dir(true); // boot: stale *.part removed, a finished .ota survives
    slot_clear();
    // the slot owner of a surviving .ota is found from its name (header is re-parsed lazily on upload only; after a
    // reboot the file is just kept for the user to delete or replace)
    DIR *d = opendir(DIR_PATH);
    if (d)
    {
        struct dirent *e;
        while ((e = readdir(d)))
        {
            size_t l = strlen(e->d_name);
            uint64_t ieee;
            if (l == 20 && !strcmp(e->d_name + 16, ".ota"))
            {
                char id[17];
                memcpy(id, e->d_name, 16);
                id[16] = 0;
                char p[sizeof(DIR_PATH) + 264];
                snprintf(p, sizeof(p), DIR_PATH "/%s", e->d_name);
                struct stat sb;
                uint8_t first[69];
                FILE *g = fopen(p, "rb");
                size_t n = g ? fread(first, 1, sizeof(first), g) : 0;
                if (g) fclose(g);
                if (zb_ieee_parse(id, &ieee) && !stat(p, &sb))
                {
                    s_f.ieee = ieee;
                    s_f.present = true;
                    s_f.size = sb.st_size;
                    s_f.parsed = zb_ota_hdr_parse(first, n, &s_f.h) == ESP_OK;
                }
                break;
            }
        }
        closedir(d);
    }
    const esp_timer_create_args_t ta = {.callback = done_timeout, .name = "zbota_done"};
    esp_timer_create(&ta, &s_done_tmr);

    static const struct
    {
        const char *uri;
        httpd_method_t m;
        esp_err_t (*h)(httpd_req_t *);
    } T[] = {
        {"/api/zbota/query", HTTP_POST, h_query},   {"/api/zbota/upload", HTTP_POST, h_upload},
        {"/api/zbota/status", HTTP_GET, h_status},  {"/api/zbota/start", HTTP_POST, h_start},
        {"/api/zbota/cancel", HTTP_POST, h_cancel}, {"/api/zbota/tune", HTTP_POST, h_tune}, {"/api/zbota/delete", HTTP_POST, h_delete},
        {"/api/zbota/keep", HTTP_POST, h_keep},
    };
    for (size_t i = 0; i < sizeof(T) / sizeof(T[0]); i++)
    {
        httpd_uri_t u = {.uri = T[i].uri, .method = T[i].m, .handler = T[i].h};
        esp_err_t e = access_register(server, &u);
        if (e != ESP_OK) return e;
    }
    return ESP_OK;
}
#endif
