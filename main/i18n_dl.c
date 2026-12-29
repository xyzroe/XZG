// Web UI language on the device (docs/I18N.md). systemCfg.lang (NVS) is the chosen language; English is built into the FS.
// For another language the firmware downloads websrc/json/<lang>.json from GitHub raw at the build's commit (main when that
// commit is not published), through the GitHub mirror, with the TLS roots of the certs partition. Exactly one file is kept:
// /fs_data/json/lang.json, written atomically (temp + rename), size limited, JSON-checked; NVS "i18n"/"have" = "<lang>@<commit>".
// The browser loads only what GET /json/lang.json serves and checks it against en.json (functions.js i18nSanitize).
#include "i18n_dl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "config.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ghmirror.h"
#include "i18n_logic.h"
#include "net6.h"
#include "nvs.h"
#include "tls_roots.h"

static const char *TAG = "i18n";
#define I18N_PATH "/fs_data/json/lang.json"
#define I18N_TMP "/fs_data/json/lang.tmp"
#define I18N_RAW "https://raw.githubusercontent.com/xyzroe/XZG/"
#define NVS_NS "i18n"
#define STACK 6144
#define FREE_MARGIN 16384      // left free on the FS after the download
#define TLS_MIN_FREE (32 * 1024)
#define TLS_MIN_BLOCK (18 * 1024)
#define MAX_REDIRECTS 4

typedef enum { ST_OK, ST_WAIT, ST_FAIL } st_t;
static volatile st_t s_st = ST_WAIT;
static char s_have[I18N_LANG_MAX] = "en"; // language of the file being served ("en" = none)
static char s_err[64];
static TaskHandle_t s_task;

static void meta_get(char *out, size_t sz)
{
    out[0] = '\0';
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK)
    {
        size_t n = sz;
        if (nvs_get_str(h, "have", out, &n) != ESP_OK) out[0] = '\0';
        nvs_close(h);
    }
}

static void meta_set(const char *v)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK)
    {
        if (v) nvs_set_str(h, "have", v);
        else nvs_erase_key(h, "have");
        nvs_commit(h);
        nvs_close(h);
    }
}

static bool net_up(void) { return net6_netif_usable(esp_netif_get_default_netif()); }

// GET url (redirects followed, the mirror applied) into I18N_TMP; 1 = done, 0 = retry later, -1 = 404
static int fetch(const char *url, i18n_jv_t *jv)
{
    char mu[160 + GHM_MAX];
    static ghm_rel_t rel; // one download at a time (this task)
    rel.loc[0] = '\0';
    esp_http_client_config_t cfg = {
        .url = ghm_url(systemCfg.ghMirror, url, mu, sizeof(mu)),
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 15000,
        .buffer_size = 1024,
        .buffer_size_tx = 1024,
        .event_handler = ghm_http_event,
        .user_data = &rel,
    };
    if (heap_caps_get_free_size(MALLOC_CAP_8BIT) < TLS_MIN_FREE || heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < TLS_MIN_BLOCK)
    {
        strlcpy(s_err, "low memory for TLS", sizeof(s_err));
        return 0;
    }
    esp_http_client_handle_t hc = esp_http_client_init(&cfg);
    if (!hc) { strlcpy(s_err, "HTTP client: no memory", sizeof(s_err)); return 0; }
    int res = 0;
    for (int hop = 0; hop <= MAX_REDIRECTS; hop++)
    {
        if (!tls_roots_ok() || esp_http_client_open(hc, 0) != ESP_OK)
        {
            int tc = 0, tf = 0;
            esp_http_client_get_and_clear_last_tls_error(hc, &tc, &tf);
            const char *why = tls_roots_why(tc, tf);
            strlcpy(s_err, why ? why : "connect failed", sizeof(s_err));
            break;
        }
        int64_t len = esp_http_client_fetch_headers(hc);
        int status = esp_http_client_get_status_code(hc);
        if (status == 200)
        {
            size_t total = 0;
            size_t fsTot = 0, fsUsed = 0;
            esp_littlefs_info("littlefs", &fsTot, &fsUsed);
            size_t room = fsTot > fsUsed + FREE_MARGIN ? fsTot - fsUsed - FREE_MARGIN : 0;
            if (len > I18N_FILE_MAX || (len > 0 && (size_t)len > room))
            {
                snprintf(s_err, sizeof(s_err), len > I18N_FILE_MAX ? "file too large" : "no room on the FS");
                break;
            }
            FILE *f = fopen(I18N_TMP, "wb");
            char *buf = malloc(1024);
            if (!f || !buf)
            {
                strlcpy(s_err, f ? "no memory" : "cannot write the FS", sizeof(s_err));
                if (f) fclose(f);
                free(buf);
                break;
            }
            i18n_jv_init(jv);
            int n;
            bool okw = true;
            while ((n = esp_http_client_read(hc, buf, 1024)) > 0)
            {
                total += n;
                if (total > I18N_FILE_MAX || total > room) { strlcpy(s_err, "file too large", sizeof(s_err)); okw = false; break; }
                if (!i18n_jv_feed(jv, buf, n)) { strlcpy(s_err, "not valid JSON", sizeof(s_err)); okw = false; break; }
                if (fwrite(buf, 1, n, f) != (size_t)n) { strlcpy(s_err, "FS write failed", sizeof(s_err)); okw = false; break; }
            }
            free(buf);
            if (fclose(f) != 0 && okw) { strlcpy(s_err, "FS write failed", sizeof(s_err)); okw = false; }
            if (okw && (n < 0 || !esp_http_client_is_complete_data_received(hc))) { strlcpy(s_err, "download cut", sizeof(s_err)); okw = false; }
            if (okw && !i18n_jv_done(jv)) { strlcpy(s_err, "not valid JSON", sizeof(s_err)); okw = false; }
            if (okw) res = 1;
            else remove(I18N_TMP);
            ESP_LOGI(TAG, "%u bytes, %s", (unsigned)total, okw ? "ok" : s_err);
            break;
        }
        if (status == 404 || status == 410) { snprintf(s_err, sizeof(s_err), "HTTP %d", status); res = -1; break; }
        if (status < 301 || status > 308 || status == 304 || status == 305 || status == 306)
        {
            snprintf(s_err, sizeof(s_err), status > 0 ? "HTTP %d" : "no HTTP response", status);
            break;
        }
        esp_http_client_flush_response(hc, NULL);
        esp_err_t e = ghm_follow(hc, &rel, systemCfg.ghMirror);
        esp_http_client_close(hc);
        if (e != ESP_OK) { strlcpy(s_err, "bad redirect", sizeof(s_err)); break; }
        if (hop == MAX_REDIRECTS) strlcpy(s_err, "too many redirects", sizeof(s_err));
    }
    esp_http_client_cleanup(hc);
    return res;
}

// one attempt for systemCfg.lang: true = done (file ready, or English)
static bool sync_once(void)
{
    char want[I18N_LANG_MAX], meta[I18N_LANG_MAX + 48], tag[I18N_LANG_MAX + 48];
    strlcpy(want, i18n_lang_ok(systemCfg.lang) ? systemCfg.lang : "en", sizeof(want));
    struct stat st;
    if (!strcmp(want, "en"))
    {
        strlcpy(s_have, "en", sizeof(s_have));
        remove(I18N_PATH);
        meta_set(NULL);
        return true;
    }
    snprintf(tag, sizeof(tag), "%s@%s", want, XZG_COMMIT);
    meta_get(meta, sizeof(meta));
    if (!strcmp(meta, tag) && stat(I18N_PATH, &st) == 0 && st.st_size > 2)
    {
        strlcpy(s_have, want, sizeof(s_have));
        return true;
    }
    strlcpy(s_have, "en", sizeof(s_have)); // a file of another language or version is not served
    remove(I18N_PATH);
    meta_set(NULL);
    if (!net_up()) { strlcpy(s_err, "no network", sizeof(s_err)); return false; }
    i18n_jv_t *jv = malloc(sizeof(*jv));
    if (!jv) return false;
    char url[160];
    int r = 0;
    const char *refs[] = {XZG_COMMIT, "main"};
    for (int i = 0; i < 2 && r <= 0; i++)
    {
        if (i == 1 && (r == 0 || !strcmp(XZG_COMMIT, "main"))) break; // only a 404 at the commit (not published) goes to main
        snprintf(url, sizeof(url), I18N_RAW "%s/websrc/json/%s.json", refs[i], want);
        ESP_LOGI(TAG, "download %s%s", url, systemCfg.ghMirror[0] ? " (mirror)" : "");
        r = fetch(url, jv);
    }
    free(jv);
    if (r <= 0) return false;
    if (strcmp(want, systemCfg.lang)) { remove(I18N_TMP); return false; } // changed meanwhile: next round
    if (rename(I18N_TMP, I18N_PATH) != 0) { strlcpy(s_err, "rename failed", sizeof(s_err)); remove(I18N_TMP); return false; }
    meta_set(tag);
    strlcpy(s_have, want, sizeof(s_have));
    return true;
}

static void task(void *arg)
{
    unsigned fails = 0;
    for (;;)
    {
        s_st = ST_WAIT;
        s_err[0] = '\0';
        if (sync_once())
        {
            s_st = ST_OK;
            fails = 0;
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY); // until the language changes
            continue;
        }
        bool offline = !net_up();
        // no network yet: look again every 5 s (no backoff until a real attempt failed); a failure: 30 s .. 1 h
        uint32_t s = offline ? 5 : i18n_backoff_s(++fails);
        if (!offline || fails) s_st = ST_FAIL;
        if (!offline) ESP_LOGW(TAG, "%s: %s, retry in %u s", systemCfg.lang, s_err, (unsigned)s);
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(s * 1000));
    }
}

void i18n_start(void)
{
    remove(I18N_TMP); // a download cut by a restart
    if (!s_task && xTaskCreate(task, "i18n", STACK, NULL, 2, &s_task) != pdPASS) ESP_LOGE(TAG, "no task");
}

void i18n_changed(void)
{
    if (strcmp(s_have, systemCfg.lang)) // the old file is not served any more
    {
        strlcpy(s_have, "en", sizeof(s_have));
        s_st = ST_WAIT;
    }
    if (s_task) xTaskNotifyGive(s_task);
}

// The one language file, or {} (English) while there is none. Headers: X-Lang = language served (en = English only),
// X-Lang-Want = chosen language, X-Lang-State = ok | wait (downloading / no network yet) | fail, X-Lang-Err = reason
esp_err_t i18n_serve(httpd_req_t *req)
{
    char have[I18N_LANG_MAX];
    strlcpy(have, s_have, sizeof(have));
    const char *want = i18n_lang_ok(systemCfg.lang) ? systemCfg.lang : "en";
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Lang-Want", want);
    httpd_resp_set_hdr(req, "X-Lang-State", !strcmp(have, want) ? "ok" : s_st == ST_FAIL ? "fail" : "wait");
    static char err[64]; // headers are sent with the first chunk; one request at a time on this server task
    strlcpy(err, s_err, sizeof(err));
    if (err[0]) httpd_resp_set_hdr(req, "X-Lang-Err", err);
    FILE *f = strcmp(have, "en") ? fopen(I18N_PATH, "rb") : NULL;
    httpd_resp_set_hdr(req, "X-Lang", f ? have : "en");
    if (!f) return httpd_resp_sendstr(req, "{}");
    char *buf = malloc(2048);
    if (!buf) { fclose(f); return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory"); }
    size_t n;
    esp_err_t e = ESP_OK;
    while (e == ESP_OK && (n = fread(buf, 1, 2048, f)) > 0) e = httpd_resp_send_chunk(req, buf, n);
    free(buf);
    fclose(f);
    if (e == ESP_OK) e = httpd_resp_send_chunk(req, NULL, 0);
    return e;
}
