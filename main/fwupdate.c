// GitHub firmware/filesystem updater, see docs/OTA_UPDATE.md.
// There is one app slot: the app is installed by the loader (ldr_handoff.h). This file checks releases, hands the app over,
// and writes what the loader does not: the web filesystem, the loader itself and its TLS roots (certs).
// A 5 s esp_timer tick decides what is due; the work runs in a short-lived task (its stack is only needed then).
#include "net6.h"
#include "fwupdate.h"
#include "bootgate.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "config.h"
#include "esp_crt_bundle.h"
#include "tls_roots.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_chip_info.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "fwupdate_manifest.h"
#include "ldr_handoff.h"
#include "nvs.h"
#include "ota.h"
#include "psa/crypto.h"
#include "timesync.h"
#include "uarts.h"
#include "xzg_parts.h"
#include "zb_ctl.h"

#define FSREV_FILE "/fs_data/fsrev.txt"
#define NVS_NS "fwu"

#define TASK_STACK 10240
#define TICK_S 5
#define FS_DELAY_S 10       // after the network is up
#define CHECK_DELAY_S 120   // same
#define CHECK_PERIOD_S 86400
#define CHECK_RETRY_S 3600
#define PARTS_DELAY_S 45    // same; loader and certs of this release
#define FS_MAX_TRIES 3
#define PARTS_DONE 0xFF
#define IO_BUF 4096
#define HTTP_TIMEOUT_MS 15000
#define DOWNLOAD_MAX_S 900
#define MAX_REDIRECTS 5
// TLS needs one ~16.7 KB record buffer (CDN data records) and ~30 KB in total during the handshake
#define TLS_MIN_FREE (32 * 1024)
#define TLS_MIN_BLOCK (18 * 1024)

static const char *TAG = "fwu";
extern SystemConfigStruct systemCfg;

typedef enum
{
    JOB_NONE,
    JOB_CHECK,
    JOB_INSTALL,
    JOB_FS,
    JOB_PARTS,
    JOB_GOOD
} job_t;

typedef enum
{
    RES_OK,
    RES_RETRY, // network, memory, device busy: worth retrying
    RES_BAD    // release missing or invalid: counts as a failed attempt
} res_t;

static SemaphoreHandle_t s_lock; // s_st, s_job, s_app
static fwu_status_t s_st;
static job_t s_job;
static char s_want_tag[40]; // release to check on the next JOB_CHECK, "" = latest
static fwum_asset_t s_app; // app asset of the available release
static fwum_asset_t s_fs;  // its web FS (size 0 = none)
static char s_fs_rel[48];  // fsRev of that web FS
static uint32_t s_app_ts;  // and its commit time
static fwum_asset_t s_own; // app asset of the release that is this build, until it is stored as last good
static char s_fs_cur[48];
// web FS revision ("" before fwu init / no fsrev.txt / while the FS is being rewritten or unmounted: no ETag then)
const char *fwu_fs_rev(void) { return (ota_fs_offline() || ota_fs_incomplete()) ? "" : s_fs_cur; }

// Re-read fsrev.txt after the web FS was rewritten without a reboot, so the ETag never carries the old revision.
void fwu_fs_rev_reload(void)
{
    char t[sizeof(s_fs_cur)] = "";
    FILE *f = ota_fs_offline() ? NULL : fopen(FSREV_FILE, "r");
    if (f)
    {
        if (fgets(t, sizeof(t), f))
            t[strcspn(t, "\r\n ")] = '\0';
        fclose(f);
    }
    strcpy(s_fs_cur, t);
}
static void (*volatile s_listener)(void);

// Schedule, uptime seconds
// Boot TLS work the boot gate waits for (#327): bits of the jobs that have not had their first attempt yet
#define BOOT_CHECK 1
#define BOOT_FS 2
#define BOOT_PARTS 4
static volatile bool s_boot_known; // the network came up and the bits below are set
static volatile uint8_t s_boot_left;
static volatile int64_t s_next_check = INT64_MAX, s_next_fs = INT64_MAX, s_next_parts = INT64_MAX, s_next_good;
static volatile bool s_fs_reset; // manual check: forget the failed FS attempts
static bool s_fs_want;
static unsigned s_fs_fails, s_parts_fails;

static int64_t up_s(void) { return esp_timer_get_time() / 1000000; }
static void lock(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

const char *fwu_state_name(fwu_state_t s)
{
    static const char *const names[] = {"idle", "checking", "downloading_fw", "downloading_fs", "downloading_loader", "rebooting", "error"};
    return (unsigned)s < sizeof(names) / sizeof(names[0]) ? names[s] : "error";
}

void fwu_set_listener(void (*cb)(void)) { s_listener = cb; }

static void notify(void)
{
    void (*cb)(void) = s_listener;
    if (cb)
    {
        cb();
    }
}

bool fwu_downloading(void)
{
    fwu_state_t s = *(volatile fwu_state_t *)&s_st.state;
    return s == FWU_DOWNLOADING_FW || s == FWU_DOWNLOADING_FS || s == FWU_DOWNLOADING_LOADER;
}

static void set_state(fwu_state_t state, const char *error)
{
    lock();
    s_st.state = state;
    s_st.progress = 0;
    strlcpy(s_st.error, error, sizeof(s_st.error));
    unlock();
    if (error[0])
    {
        ESP_LOGE(TAG, "%s", error);
    }
}

static void set_progress(uint32_t done, uint32_t total)
{
    uint8_t pct = (uint64_t)done * 100 / total;
    lock();
    bool changed = pct != s_st.progress;
    s_st.progress = pct;
    unlock();
    if (changed)
    {
        notify();
    }
}

void fwu_status(fwu_status_t *out)
{
    if (!s_lock)
    {
        memset(out, 0, sizeof(*out));
        return;
    }
    lock();
    *out = s_st;
    unlock();
}

static bool fwu_busy(void) { return s_job != JOB_NONE; } // any job, also a mere check

static const esp_partition_t *app_part(void) { return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, XZG_PART_APP); }
static const esp_partition_t *ldr_part(void) { return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, XZG_PART_LOADER); }
static const esp_partition_t *fs_part(void) { return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, XZG_SUB_WEBFS, XZG_PART_WEBFS); }
static const esp_partition_t *certs_part(void) { return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, XZG_SUB_CERTS, XZG_PART_CERTS); }

static const char *board_variant(char *out, size_t size)
{
    const esp_partition_t *a = app_part(), *l = ldr_part(), *f = fs_part();
#if CONFIG_SPIRAM_MODE_OCT
    const bool octal = true;
#else
    const bool octal = false;
#endif
    esp_chip_info_t ci;
    esp_chip_info(&ci); // cores from the eFuse
    out[0] = '\0';
    return a && l && f ? fwum_variant(out, size, CONFIG_IDF_TARGET, octal, ci.cores, a->size, l->address, f->address, f->size) : out;
}

cJSON *fwu_json(void)
{
    cJSON *o = cJSON_CreateObject();
    if (!o || !s_lock)
    {
        return o;
    }
    lock();
    cJSON_AddStringToObject(o, "state", fwu_state_name(s_st.state));
    cJSON_AddNumberToObject(o, "progress", s_st.progress);
    cJSON_AddBoolToObject(o, "available", s_st.available);
    cJSON_AddNumberToObject(o, "checked", s_st.checked);
    cJSON_AddStringToObject(o, "current", VERSION);
    cJSON_AddStringToObject(o, "latest", s_st.latest);
    cJSON_AddStringToObject(o, "tag", s_st.tag);
    cJSON_AddStringToObject(o, "url", s_st.url);
    cJSON_AddStringToObject(o, "notes", s_st.notes);
    cJSON_AddBoolToObject(o, "fsStale", s_st.fsStale);
    cJSON_AddStringToObject(o, "fsRev", XZG_FS_REV);
    cJSON_AddStringToObject(o, "fsCur", s_fs_cur);
    cJSON_AddStringToObject(o, "error", s_st.error);
    unlock();
    cJSON_AddBoolToObject(o, "auto", systemCfg.updAutoCheck);
    cJSON_AddStringToObject(o, "repo", FWU_DEFAULT_REPO);
    char variant[FWUM_VARIANT_MAX];
    cJSON_AddStringToObject(o, "variant", board_variant(variant, sizeof(variant)));
    return o;
}

void fwu_add_root(cJSON *json)
{
    if (!s_lock)
    {
        return;
    }
    lock();
    cJSON_AddBoolToObject(json, "updAvail", s_st.available);
    cJSON_AddStringToObject(json, "updLatest", s_st.latest);
    cJSON_AddStringToObject(json, "updState", fwu_state_name(s_st.state));
    cJSON_AddNumberToObject(json, "updProgress", s_st.progress);
    cJSON_AddBoolToObject(json, "fsStale", s_st.fsStale);
    unlock();
}

// ---------- NVS: release handed to the loader last (tag, commit time), attempts for one revision of FS / loader ----------

static void nvs_load_tag(char *tag, size_t size)
{
    nvs_handle_t h;
    tag[0] = '\0';
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK)
    {
        if (nvs_get_str(h, "tag", tag, &size) != ESP_OK)
        {
            tag[0] = '\0';
        }
        nvs_close(h);
    }
}

static uint32_t nvs_load_tried(void)
{
    nvs_handle_t h;
    uint32_t ts = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK)
    {
        nvs_get_u32(h, "tagTs", &ts);
        nvs_close(h);
    }
    return ts;
}

static void nvs_save_tag(const char *tag, uint32_t ts)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK)
    {
        nvs_set_str(h, "tag", tag);
        nvs_set_u32(h, "tagTs", ts);
        nvs_commit(h);
        nvs_close(h);
    }
}

// Counter `cnt` belongs to the revision in `key`; another revision starts at 0
static uint8_t tries_get(const char *key, const char *cnt, const char *want)
{
    nvs_handle_t h;
    uint8_t n = 0;
    char rev[48] = "";
    size_t len = sizeof(rev);
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK)
    {
        if (nvs_get_str(h, key, rev, &len) == ESP_OK && strcmp(rev, want) == 0)
        {
            nvs_get_u8(h, cnt, &n);
        }
        nvs_close(h);
    }
    return n;
}

static void tries_set(const char *key, const char *cnt, const char *rev, uint8_t n)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK)
    {
        nvs_set_str(h, key, rev);
        nvs_set_u8(h, cnt, n);
        nvs_commit(h);
        nvs_close(h);
    }
}

static uint8_t fs_tries(void) { return tries_get("fsRev", "fsTry", XZG_FS_REV); }
static void fs_tries_set(uint8_t n) { tries_set("fsRev", "fsTry", XZG_FS_REV, n); }
// Loader and certs of this build's release: writes started, PARTS_DONE = nothing left to do
static uint8_t parts_tries(void) { return tries_get("ptRev", "ptTry", XZG_COMMIT); }
static void parts_tries_set(uint8_t n) { tries_set("ptRev", "ptTry", XZG_COMMIT, n); }

// ---------- HTTPS ----------

// GET following redirects (a new TLS connection each, https only). On RES_OK the body is ready to read.
static res_t http_get(const char *url, esp_http_client_handle_t *out, int64_t *len, char *err, size_t errSize)
{
    *out = NULL;
    char mu[LDR_URL_MAX + GHM_MAX];
    static ghm_rel_t rel; // one download at a time (the update task)
    rel.loc[0] = '\0';
    esp_http_client_config_t cfg = {
        .url = ghm_url(systemCfg.ghMirror, url, mu, sizeof(mu)), // GitHub host -> mirror host (ghmirror.h)
        .crt_bundle_attach = esp_crt_bundle_attach, // roots of the certs partition (tls_roots.c), none in the image
        .timeout_ms = HTTP_TIMEOUT_MS,
        .buffer_size = 1024,
        .buffer_size_tx = 2048, // the CDN redirect target is ~1 KB long
        .keep_alive_enable = true,
        .event_handler = ghm_http_event, // keeps a relative Location (ghproxy.net) for ghm_follow
        .user_data = &rel,
    };
    esp_http_client_handle_t hc = esp_http_client_init(&cfg);
    if (!hc)
    {
        strlcpy(err, "HTTP client: no memory", errSize);
        return RES_RETRY;
    }
    res_t res = RES_RETRY;
    for (int hop = 0; hop <= MAX_REDIRECTS; hop++)
    {
        size_t freeNow = heap_caps_get_free_size(MALLOC_CAP_8BIT), block = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
        if (freeNow < TLS_MIN_FREE || block < TLS_MIN_BLOCK)
        {
            snprintf(err, errSize, "low memory for TLS (%u free, %u block)", (unsigned)freeNow, (unsigned)block);
            break;
        }
        esp_err_t e = tls_roots_ok() ? esp_http_client_open(hc, 0) : ESP_FAIL;
        if (e != ESP_OK)
        {
            int tc = 0, tf = 0;
            esp_http_client_get_and_clear_last_tls_error(hc, &tc, &tf);
            const char *why = tls_roots_why(tc, tf); // no roots / untrusted certificate: say so (UI + log)
            if (why)
                snprintf(err, errSize, "%s", why);
            else
                snprintf(err, errSize, "connect failed: %s", esp_err_to_name(e));
            break;
        }
        *len = esp_http_client_fetch_headers(hc);
        int status = esp_http_client_get_status_code(hc);
        if (*len < 0 || status <= 0)
        {
            strlcpy(err, "no HTTP response", errSize);
            break;
        }
        if (status == 200)
        {
            err[0] = '\0'; // no leftover of the redirect hops: the caller shows err next to a successful state
            *out = hc;
            return RES_OK;
        }
        if (status != 301 && status != 302 && status != 303 && status != 307 && status != 308)
        {
            snprintf(err, errSize, "HTTP %d", status);
            res = status == 404 || status == 410 ? RES_BAD : RES_RETRY;
            break;
        }
        esp_http_client_flush_response(hc, NULL); // the parser must reach the end of the message before its reuse
        e = ghm_follow(hc, &rel, systemCfg.ghMirror); // relative Location kept; a GitHub CDN target goes to the mirror too
        esp_http_client_close(hc);
        if (e != ESP_OK)
        {
            snprintf(err, errSize, "bad redirect: %s", esp_err_to_name(e));
            break;
        }
    }
    if (res == RES_RETRY && !err[0]) // the loop ended on the hop limit (every other exit sets its own message)
    {
        strlcpy(err, "too many redirects", errSize);
    }
    esp_http_client_cleanup(hc);
    return res;
}

static const char *manifest_parse(const char *body, fwum_t *m)
{
    const esp_partition_t *a = app_part(), *l = ldr_part(), *f = fs_part(), *c = certs_part();
    char variant[FWUM_VARIANT_MAX];
    const fwum_board_t b = {.chip = CONFIG_IDF_TARGET, .variant = board_variant(variant, sizeof(variant)), .appMax = a ? a->size : 0,
                            .loaderMax = l ? l->size : 0, .fsSize = f ? f->size : 0, .certsSize = c ? c->size : 0};
    return fwum_parse(body, &b, m);
}

// GitHub URL of a release file. Stays a GitHub URL (also in the loader command and last_url); http_get and the loader move it
// to the mirror host when one is set (ghmirror.h, ldr key "ghm"), so clearing the mirror later needs nothing else.
static void release_url(char *out, size_t size, const char *tag, const char *file)
{
    if (tag)
    {
        snprintf(out, size, XZG_RELEASE_BASE "/download/%s/%s", tag, file);
    }
    else
    {
        snprintf(out, size, XZG_RELEASE_BASE "/latest/download/%s", file);
    }
}

// tag NULL = latest release
static res_t manifest_fetch(const char *tag, fwum_t *m, char *err, size_t errSize)
{
    char url[LDR_URL_MAX + 1];
    memset(m, 0, sizeof(*m));
    release_url(url, sizeof(url), tag, "manifest.json");
    esp_http_client_handle_t hc;
    int64_t len;
    res_t res = http_get(url, &hc, &len, err, errSize);
    if (res != RES_OK)
    {
        return res;
    }
    char *body = malloc(FWUM_MAX + 1);
    int got = 0, n = 0;
    if (body)
    {
        while (got < FWUM_MAX && (n = esp_http_client_read(hc, body + got, FWUM_MAX - got)) > 0)
        {
            got += n;
        }
    }
    bool complete = esp_http_client_is_complete_data_received(hc);
    esp_http_client_cleanup(hc); // TLS memory back before the JSON parser
    if (!body)
    {
        strlcpy(err, "no memory", errSize);
        return RES_RETRY;
    }
    if (len > FWUM_MAX || got >= FWUM_MAX)
    {
        strlcpy(err, "manifest too large", errSize);
        res = RES_BAD;
    }
    else if (n < 0 || !complete)
    {
        strlcpy(err, "manifest download interrupted", errSize);
        res = RES_RETRY;
    }
    else
    {
        body[got] = '\0';
        const char *why = manifest_parse(body, m);
        if (why)
        {
            strlcpy(err, why, errSize);
            res = RES_BAD;
        }
        else if (tag && strcmp(tag, m->tag) != 0)
        {
            strlcpy(err, "manifest: tag mismatch", errSize);
            res = RES_BAD;
        }
    }
    free(body);
    return res;
}

// Hash of what is really in the flash
static bool flash_matches(const esp_partition_t *p, const fwum_asset_t *a, uint8_t *buf)
{
    psa_hash_operation_t op = PSA_HASH_OPERATION_INIT;
    bool ok = psa_hash_setup(&op, PSA_ALG_SHA_256) == PSA_SUCCESS;
    for (uint32_t off = 0; ok && off < a->size;)
    {
        size_t n = MIN(a->size - off, IO_BUF);
        ok = esp_partition_read(p, off, buf, n) == ESP_OK && psa_hash_update(&op, buf, n) == PSA_SUCCESS;
        off += n;
    }
    ok = ok && psa_hash_verify(&op, a->sha, sizeof(a->sha)) == PSA_SUCCESS;
    psa_hash_abort(&op);
    return ok;
}

// Streams one asset. IMG_UNKNOWN: hash only, with `ram` (a->size bytes) also a copy there; otherwise the flash is written.
static res_t download(const char *tag, const fwum_asset_t *a, img_type_t type, uint8_t *ram, char *err, size_t errSize)
{
    char url[LDR_URL_MAX + 1];
    release_url(url, sizeof(url), tag, a->file);
    uint8_t *buf = malloc(IO_BUF);
    if (!buf)
    {
        strlcpy(err, "no memory", errSize);
        return RES_RETRY;
    }
    esp_http_client_handle_t hc;
    int64_t len;
    res_t res = http_get(url, &hc, &len, err, errSize);
    if (res != RES_OK)
    {
        free(buf);
        return res;
    }
    ota_writer_t w = {0};
    psa_hash_operation_t op = PSA_HASH_OPERATION_INIT;
    uint32_t got = 0;
    int64_t deadline = up_s() + DOWNLOAD_MAX_S;
    esp_err_t e = ESP_OK;
    res = RES_RETRY;
    if (len > 0 && len != a->size)
    {
        strlcpy(err, "file size differs from the manifest", errSize);
        res = RES_BAD;
        goto out;
    }
    if (psa_hash_setup(&op, PSA_ALG_SHA_256) != PSA_SUCCESS)
    {
        strlcpy(err, "SHA-256 init failed", errSize);
        goto out;
    }
    if (type != IMG_UNKNOWN && (e = ota_writer_begin(&w, type, a->size, false)) != ESP_OK)
    {
        snprintf(err, errSize, "flash init failed: %s", esp_err_to_name(e));
        goto out;
    }
    while (got < a->size)
    {
        int n = esp_http_client_read(hc, (char *)buf, MIN(a->size - got, IO_BUF));
        if (n <= 0 || up_s() > deadline)
        {
            snprintf(err, errSize, "download interrupted at %" PRIu32 " of %" PRIu32, got, a->size);
            goto out;
        }
        if (psa_hash_update(&op, buf, n) != PSA_SUCCESS)
        {
            strlcpy(err, "SHA-256 failed", errSize);
            goto out;
        }
        if (type != IMG_UNKNOWN && (e = ota_writer_write(&w, buf, n)) != ESP_OK)
        {
            snprintf(err, errSize, "flash write failed: %s", esp_err_to_name(e));
            goto out;
        }
        if (ram)
        {
            memcpy(ram + got, buf, n);
        }
        got += n;
        set_progress(got, a->size);
    }
    if (psa_hash_verify(&op, a->sha, sizeof(a->sha)) != PSA_SUCCESS)
    {
        strlcpy(err, "SHA-256 mismatch", errSize);
        res = RES_BAD;
        goto out;
    }
    if (type != IMG_UNKNOWN && !flash_matches(w.part, a, buf))
    {
        strlcpy(err, "flash verification failed", errSize);
        goto out;
    }
    if (type != IMG_UNKNOWN && (e = ota_writer_finish(&w)) != ESP_OK)
    {
        snprintf(err, errSize, "finish failed: %s", esp_err_to_name(e));
        goto out;
    }
    res = RES_OK;
out:
    if (res != RES_OK)
    {
        ota_writer_abort(&w);
    }
    psa_hash_abort(&op);
    esp_http_client_cleanup(hc);
    free(buf);
    return res;
}

// ---------- Jobs (worker task) ----------

static void reboot(void)
{
    set_state(FWU_REBOOTING, "");
    notify();
    vTaskDelay(pdMS_TO_TICKS(1500)); // last MQTT/SSE messages
    esp_restart();
}

// The radio must not be disturbed while somebody flashes it
static bool radio_busy(void)
{
    return uarts_flash_mode() || zb_ctl_is_busy(0) || zb_ctl_is_busy(1);
}

// The manifest describes exactly this build
static bool own_release(const fwum_t *m) { return m->ts == XZG_COMMIT_TS && strcmp(m->tag, XZG_RELEASE_TAG) == 0; }

// Not waiting for its confirmation. No state (otadata blank: flashed over USB) counts as confirmed.
static bool app_confirmed(void)
{
    esp_ota_img_states_t st;
    esp_err_t e = esp_ota_get_state_partition(esp_ota_get_running_partition(), &st);
    return e != ESP_OK || (st != ESP_OTA_IMG_NEW && st != ESP_OTA_IMG_PENDING_VERIFY);
}

static void job_check(fwum_t *m)
{
    char err[80] = "";
    set_state(FWU_CHECKING, "");
    notify();
    char want[40];
    lock();
    strlcpy(want, s_want_tag, sizeof(want));
    s_want_tag[0] = '\0';
    unlock();
    res_t r = manifest_fetch(want[0] ? want : NULL, m, err, sizeof(err));
    if (r != RES_OK && strcmp(err, "HTTP 404") == 0)
    {
        strlcpy(err, want[0] ? "this release has no firmware (manifest.json)" : "no release with a firmware manifest", sizeof(err));
    }
    if (r == RES_OK)
    {
        lock();
        // a release picked by the user may also be an older one; the latest one must be newer
        s_st.available = want[0] ? strcmp(m->tag, XZG_RELEASE_TAG) != 0 : fwul_newer(m->ts, m->tag, XZG_COMMIT_TS, XZG_RELEASE_TAG);
        s_st.checked = timesync_valid() ? (uint32_t)time(NULL) : 0;
        strlcpy(s_st.latest, m->version, sizeof(s_st.latest));
        strlcpy(s_st.tag, m->tag, sizeof(s_st.tag));
        strlcpy(s_st.url, m->url, sizeof(s_st.url));
        strlcpy(s_st.notes, m->notes, sizeof(s_st.notes));
        s_app = m->app;
        s_fs = m->fs;
        strlcpy(s_fs_rel, m->fsRev, sizeof(s_fs_rel));
        s_app_ts = m->ts;
        bool avail = s_st.available;
        unlock();
        ESP_LOGI(TAG, "latest release %s%s", m->tag, avail ? " (newer)" : "");
        if (own_release(m))
        {
            lock();
            s_own = m->app;
            unlock();
        }
    }
    s_next_check = r == RES_OK ? INT64_MAX : up_s() + CHECK_RETRY_S + esp_random() % 1800;
    set_state(r == RES_OK ? FWU_IDLE : FWU_ERROR, err);
}

// The file must be there with the right size before the board leaves the running app for it
static res_t probe(const char *url, const fwum_asset_t *a, char *err, size_t errSize)
{
    esp_http_client_handle_t hc;
    int64_t len;
    res_t res = http_get(url, &hc, &len, err, errSize);
    if (res == RES_OK)
    {
        esp_http_client_cleanup(hc);
        if (len > 0 && len != a->size)
        {
            strlcpy(err, "file size differs from the manifest", errSize);
            res = RES_BAD;
        }
    }
    return res;
}

// Hands the release to the loader, which downloads it into the app slot, checks the hash and starts it.
// The caller (fwu_install) holds the OTA lock and has set the state
static void job_install(void)
{
    char err[80] = "", tag[40], fsrel[48];
    fwum_asset_t a, fs;
    static ldr_cmd_t c; // two URLs: keep it off the worker stack
    memset(&c, 0, sizeof(c));
    c.op = LDR_OP_APP_URL;
    c.has_sha = true;
    notify();
    lock();
    strlcpy(tag, s_st.tag, sizeof(tag));
    a = s_app;
    fs = s_fs;
    strlcpy(fsrel, s_fs_rel, sizeof(fsrel));
    c.seq = s_app_ts;
    unlock();
    release_url(c.url, sizeof(c.url), tag, a.file);
    c.size = a.size;
    memcpy(c.sha, a.sha, sizeof(c.sha));
    bool fs_differs = strcmp(fsrel, s_fs_cur) != 0 || ota_fs_incomplete();
    if (fwul_install_op(ldr_proto(), fs.size && fs.file[0], fs_differs) == LDR_OP_APP_FS_URL)
    {
        char ferr[80];
        release_url(c.fsurl, sizeof(c.fsurl), tag, fs.file);
        // without the file the loader would end in recovery: then the app updates its web FS itself as before
        if (probe(c.fsurl, &fs, ferr, sizeof(ferr)) == RES_OK)
        {
            c.op = LDR_OP_APP_FS_URL;
            c.fssize = fs.size;
            memcpy(c.fssha, fs.sha, sizeof(c.fssha));
            c.has_fssha = true;
        }
        else
        {
            ESP_LOGW(TAG, "web FS of %s: %s, the app will update it itself", tag, ferr);
            c.fsurl[0] = '\0';
        }
    }
    ESP_LOGW(TAG, "install %s (loader op %u%s)", tag, c.op, c.op == LDR_OP_APP_FS_URL ? ": app + web FS" : "");
    const char *why = NULL;
    if ((strncmp(c.url, "https://", 8) == 0 || strncmp(c.fsurl, "https://", 8) == 0) && !ldr_has_roots())
    {
        strlcpy(err, "the loader has no TLS roots (certs partition)", sizeof(err));
    }
    else if (probe(c.url, &a, err, sizeof(err)) == RES_OK)
    {
        esp_err_t e = ldr_handoff_arm(&c, &why);
        if (e == ESP_OK)
        {
            nvs_save_tag(tag, c.seq);
            reboot();
        }
        strlcpy(err, why ? why : esp_err_to_name(e), sizeof(err));
    }
    ota_unlock();
    set_state(FWU_ERROR, err);
}

// Finds the release of this firmware (tag of the last install, else the tag of this build): with the filesystem it expects,
// or `exact` = made from the same commit
static res_t own_manifest(fwum_t *m, bool exact, char *err, size_t errSize)
{
    char nvsTag[40];
    nvs_load_tag(nvsTag, sizeof(nvsTag));
    const char *tags[] = {nvsTag, XZG_RELEASE_TAG};
    res_t res = RES_BAD;
    strlcpy(err, "no release for this firmware", errSize);
    for (int i = 0; i < 2; i++)
    {
        if (!fwul_tag_valid(tags[i], sizeof(nvsTag)) || (i && strcmp(tags[0], tags[1]) == 0))
        {
            continue;
        }
        res = manifest_fetch(tags[i], m, err, errSize);
        if (res == RES_RETRY)
        {
            return res;
        }
        if (res == RES_OK)
        {
            if (exact ? m->ts == XZG_COMMIT_TS : strcmp(m->fsRev, XZG_FS_REV) == 0)
            {
                return RES_OK;
            }
            strlcpy(err, exact ? "release is another build" : "release has another filesystem revision", errSize);
            res = RES_BAD;
        }
    }
    return res;
}

static void job_fs(fwum_t *m)
{
    char err[80] = "", msg[80];
    if (s_fs_reset)
    {
        s_fs_reset = false;
        s_fs_fails = 0;
        fs_tries_set(0);
    }
    uint8_t tries = fs_tries();
    if (tries >= FS_MAX_TRIES)
    {
        s_next_fs = INT64_MAX;
        set_state(FWU_ERROR, "filesystem update failed 3 times");
        return;
    }
    if (radio_busy() || ota_busy())
    {
        s_next_fs = up_s() + 60;
        return;
    }
    set_state(FWU_DOWNLOADING_FS, "");
    notify();
    res_t r = own_manifest(m, false, err, sizeof(err));
    const bool locked = r == RES_OK; // only with something to install: looking for it must not refuse uploads
    if (locked && (radio_busy() || !ota_trylock()))
    {
        set_state(FWU_IDLE, "");
        s_next_fs = up_s() + 60;
        return;
    }
    // Pass 1 checks the file before the old filesystem is erased; pointless when that is already gone
    if (r == RES_OK && !ota_fs_incomplete())
    {
        r = download(m->tag, &m->fs, IMG_UNKNOWN, NULL, err, sizeof(err));
        set_progress(0, 1);
    }
    bool counted = r == RES_BAD;
    if (r == RES_OK)
    {
        counted = true;
        fs_tries_set(tries + 1); // before the erase: survives a crash or power loss
        r = download(m->tag, &m->fs, IMG_FS, NULL, err, sizeof(err));
        if (r == RES_OK)
        {
            fs_tries_set(0);
            ESP_LOGW(TAG, "fs %s written", XZG_FS_REV);
            reboot();
        }
    }
    else if (counted)
    {
        fs_tries_set(tries + 1);
    }
    if (locked)
        ota_unlock();
    s_fs_fails++;
    s_next_fs = counted && tries + 1 >= FS_MAX_TRIES ? INT64_MAX : up_s() + fwul_backoff_s(s_fs_fails);
    snprintf(msg, sizeof(msg), "FS: %.74s", err);
    set_state(FWU_ERROR, msg);
}

static res_t loader_update(const fwum_t *m, uint8_t tries, char *err, size_t errSize)
{
    const esp_partition_t *p = ldr_part();
    uint8_t *buf = malloc(IO_BUF);
    bool same = p && buf && flash_matches(p, &m->loader, buf);
    free(buf);
    if (!p || !buf)
    {
        strlcpy(err, p ? "no memory" : "no loader partition", errSize);
        return RES_RETRY;
    }
    if (same)
    {
        ldr_updated(m->loaderProto);
        return RES_OK;
    }
    if (tries >= FS_MAX_TRIES)
    {
        strlcpy(err, "3 writes failed", errSize);
        return RES_BAD;
    }
    // Pass 1 checks the file, so the old loader is erased only for a good one. A reset during pass 2 is harmless: otadata
    // still points to this app, the half-written loader does not verify, and this job runs again after the start.
    res_t r = download(m->tag, &m->loader, IMG_UNKNOWN, NULL, err, errSize);
    if (r == RES_OK)
    {
        parts_tries_set(tries + 1);
        ESP_LOGW(TAG, "writing the loader");
        r = download(m->tag, &m->loader, IMG_LOADER, NULL, err, errSize);
        if (r == RES_OK)
        {
            ldr_updated(m->loaderProto);
            ESP_LOGW(TAG, "loader %s written", ldr_version());
        }
    }
    return r;
}

static res_t certs_update(const fwum_t *m, char *err, size_t errSize)
{
    const esp_partition_t *p = certs_part();
    uint8_t *buf = malloc(m->certs.size);
    if (!p || !buf || m->certs.size < IO_BUF)
    {
        free(buf);
        strlcpy(err, "certs: no memory", errSize);
        return RES_RETRY;
    }
    res_t r = RES_OK;
    if (!flash_matches(p, &m->certs, buf)) // uses the first IO_BUF bytes
    {
        r = download(m->tag, &m->certs, IMG_UNKNOWN, buf, err, errSize);
        esp_err_t e = r == RES_OK ? ldr_certs_install(buf, m->certs.size) : ESP_OK;
        if (e != ESP_OK)
        {
            snprintf(err, errSize, "certs: %s", esp_err_to_name(e));
            r = e == ESP_ERR_INVALID_CRC || e == ESP_ERR_INVALID_SIZE ? RES_BAD : RES_RETRY;
        }
        else if (r == RES_OK)
        {
            free(buf);
            tls_roots_reload(); // new roots (e.g. another mirror CA) count at once, not only after the next reboot
            return r;
        }
    }
    free(buf);
    return r;
}

// Loader and TLS roots of the release this firmware came from; the loader cannot replace itself
static void job_parts(fwum_t *m)
{
    char err[80] = "", msg[80];
    if (radio_busy() || ota_busy())
    {
        s_next_parts = up_s() + 60;
        return;
    }
    res_t r = own_manifest(m, true, err, sizeof(err));
    bool found = r == RES_OK;
    if (found)
    {
        if (radio_busy() || !ota_trylock()) // not before: looking for the release must not refuse uploads
        {
            s_next_parts = up_s() + 60;
            return;
        }
        set_state(FWU_DOWNLOADING_LOADER, "");
        notify();
        r = m->certs.size ? certs_update(m, err, sizeof(err)) : RES_OK;
        res_t r2 = m->loader.size ? loader_update(m, parts_tries(), err, sizeof(err)) : RES_OK;
        r = r2 != RES_OK ? r2 : r;
        ota_unlock();
    }
    if (r == RES_OK)
    {
        parts_tries_set(PARTS_DONE);
    }
    s_next_parts = r == RES_RETRY ? up_s() + fwul_backoff_s(++s_parts_fails) : INT64_MAX;
    if (!found) // a build without a release: nothing to tell the user
    {
        ESP_LOGW(TAG, "loader check: %s", err);
        return;
    }
    snprintf(msg, sizeof(msg), "Loader: %.70s", err);
    r == RES_OK ? set_state(FWU_IDLE, "") : set_state(FWU_ERROR, msg);
}

// Release or not (USB, upload): the loader page tells the owner which file to bring back
static void job_good(void)
{
    _Static_assert(sizeof(VERSION) <= LDR_GOOD_VER_MAX + 1, "the loader could not read it");
    esp_err_t e = ldr_good_build(VERSION);
    if (e != ESP_OK)
    {
        ESP_LOGE(TAG, "last good build: %s", esp_err_to_name(e));
    }
    s_next_good = e == ESP_OK ? INT64_MAX : up_s() + 600;
}

static const char *job_name(job_t job)
{
    return job == JOB_CHECK ? "check" : job == JOB_PARTS ? "parts" : job == JOB_FS ? "fs" : job == JOB_INSTALL ? "install" : "good";
}

bool fwu_boot_tls_pending(void)
{
    return !s_boot_known || s_boot_left;
}

static void worker(void *arg)
{
    job_t job = (job_t)(intptr_t)arg;
    const bool tls = job != JOB_GOOD; // the "last good build" note is local
    if (tls)
        bootgate_tls_begin(job_name(job));
    fwum_t *m = job == JOB_INSTALL || job == JOB_GOOD ? NULL : malloc(sizeof(*m));
    if (job == JOB_INSTALL)
    {
        job_install();
    }
    else if (job == JOB_GOOD)
    {
        job_good();
    }
    else if (!m)
    {
        // push the schedule back, or the tick would restart the job every 5 s
        *(job == JOB_FS ? &s_next_fs : job == JOB_PARTS ? &s_next_parts : &s_next_check) = up_s() + 600;
        set_state(FWU_ERROR, "no memory");
    }
    else if (job == JOB_CHECK)
    {
        job_check(m);
    }
    else if (job == JOB_PARTS)
    {
        job_parts(m);
    }
    else
    {
        job_fs(m);
    }
    free(m);
    if (tls)
        bootgate_tls_end(job_name(job));
    s_boot_left &= ~(job == JOB_CHECK ? BOOT_CHECK : job == JOB_FS ? BOOT_FS : job == JOB_PARTS ? BOOT_PARTS : 0);
    lock();
    s_job = JOB_NONE;
    unlock();
    notify();
    vTaskDelete(NULL);
}

// NULL = started, else the reason. An install also takes the OTA lock and needs an available release.
static const char *start(job_t job)
{
    lock();
    const char *why = s_job != JOB_NONE ? "update task is busy" : NULL;
    if (!why && job == JOB_INSTALL)
    {
        why = !s_st.available ? "no update available" : !ldr_present() ? "no loader on this board: update over USB" : !ota_trylock() ? "another update is running" : NULL;
    }
    if (!why)
    {
        fwu_status_t *st = &s_st;
        fwu_state_t old = st->state;
        if (job == JOB_INSTALL)
        {
            st->state = FWU_DOWNLOADING_FW;
            st->progress = 0;
            st->error[0] = '\0';
        }
        s_job = job;
        if (xTaskCreate(worker, "fwu", TASK_STACK, (void *)(intptr_t)job, 4, NULL) != pdPASS)
        {
            why = "low memory";
            s_job = JOB_NONE;
            st->state = old;
            if (job == JOB_INSTALL)
            {
                ota_unlock();
            }
            else
            {
                st->state = FWU_ERROR;
                strlcpy(st->error, why, sizeof(st->error));
            }
        }
    }
    unlock();
    return why;
}

static bool parts_wanted(void)
{
    return fwul_rev_valid(XZG_COMMIT) && ldr_supported() && (parts_tries() != PARTS_DONE || !ldr_present() || !ldr_has_roots());
}

void fwu_check(void)
{
    if (!s_lock || ota_busy())
    {
        return;
    }
    if (s_fs_want) // the user asks: also give the filesystem update a fresh set of attempts
    {
        s_fs_reset = true;
        s_next_fs = up_s();
    }
    if (parts_wanted())
    {
        s_next_parts = up_s() + 10; // after the check
    }
    start(JOB_CHECK);
}

void fwu_check_tag(const char *tag)
{
    if (!s_lock || !tag || !fwul_pick_tag_valid(tag, sizeof(s_want_tag)))
    {
        return;
    }
    lock();
    bool idle = s_job == JOB_NONE;
    if (idle)
        strlcpy(s_want_tag, tag, sizeof(s_want_tag));
    unlock();
    if (idle)
        fwu_check();
}

bool fwu_install(const char **why)
{
    const char *r = NULL;
    if (!s_lock)
    {
        r = "not ready";
    }
    else if (radio_busy())
    {
        r = "radio flashing is active";
    }
    else if (heap_caps_get_free_size(MALLOC_CAP_8BIT) < TLS_MIN_FREE + TASK_STACK ||
             heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < TLS_MIN_BLOCK)
    {
        r = "low memory";
    }
    else
    {
        r = start(JOB_INSTALL);
    }
    if (r && why)
    {
        *why = r;
    }
    return r == NULL;
}

// ---------- Rollback, scheduler ----------

void fwu_mark_valid_if_pending(void)
{
    const esp_partition_t *run = esp_ota_get_running_partition();
    esp_ota_img_states_t st;
    // With another boot partition already selected the call would confirm that one instead
    if (esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY && esp_ota_get_boot_partition() == run)
    {
        ESP_LOGI(TAG, "confirmed: %s", esp_err_to_name(esp_ota_mark_app_valid_cancel_rollback()));
    }
}

static bool net_up(void)
{
    return net6_netif_usable(esp_netif_get_default_netif()); // IPv4 or ULA/global IPv6
}

// Scheduled check: the configured day (* = every day, 1..7 = Mon..Sun) and local time, once per day.
// A failed check is retried after CHECK_RETRY_S. With updAutoInst an available release is installed after the check.
static int s_sched_yday = -1;
static bool s_auto_pending;

static bool start_scheduled(int64_t now)
{
    bool tv = timesync_valid();
    time_t t = time(NULL);
    struct tm lt;
    localtime_r(&t, &lt);
    int hh = 1, mm = 0;
    sscanf(systemCfg.updCheckTime, "%d:%d", &hh, &mm);
    bool dayOk = systemCfg.updCheckDay[0] == '*' || atoi(systemCfg.updCheckDay) % 7 == lt.tm_wday;
    bool retry = tv && s_next_check != INT64_MAX && now >= s_next_check;
    bool due = tv && dayOk && lt.tm_yday != s_sched_yday && lt.tm_hour * 60 + lt.tm_min >= hh * 60 + mm;
    if (!(due || retry) || start(JOB_CHECK) != NULL)
    {
        return false;
    }
    if (due)
    {
        s_sched_yday = lt.tm_yday;
        s_auto_pending = true; // only the scheduled check installs by itself
    }
    s_next_check = INT64_MAX;
    return true;
}

static void auto_install(void)
{
    if (!s_auto_pending)
    {
        return;
    }
    lock();
    bool failed = s_st.state == FWU_ERROR, go = s_st.state == FWU_IDLE && s_st.available;
    uint32_t ts = s_app_ts;
    unlock();
    if (failed && s_next_check != INT64_MAX)
    {
        return; // the check is repeated later the same day
    }
    s_auto_pending = false;
    const char *why;
    if (go && systemCfg.updAutoInst && !fwul_auto_ok(ts, nvs_load_tried(), XZG_COMMIT_TS))
    {
        ESP_LOGW(TAG, "auto install: this release was tried before and did not stay");
    }
    else if (go && systemCfg.updAutoInst)
    {
        ESP_LOGW(TAG, "auto install");
        if (!fwu_install(&why))
        {
            ESP_LOGW(TAG, "%s", why);
        }
    }
}

// Called when fwul_is_good()
static void remember_good(void)
{
    static bool done;
    if (!done)
    {
        done = true;
        ldr_confirm_release();
    }
    lock();
    fwum_asset_t a = s_own;
    s_own.size = 0;
    unlock();
    if (a.size)
    {
        char url[LDR_URL_MAX + 1];
        release_url(url, sizeof(url), XZG_RELEASE_TAG, a.file);
        ldr_learn_release(url, a.size, a.sha);
    }
}

static void tick(void *arg)
{
    static bool marked, netSeen;
    int64_t now = up_s();
    if (!marked && now >= FWU_MARK_VALID_S)
    {
        marked = true;
        fwu_mark_valid_if_pending();
    }
    if (fwul_is_good(now, app_confirmed()))
    {
        remember_good();
        if (now >= s_next_good && ldr_supported() && !fwu_busy() && !ota_busy())
        {
            s_next_good = now + 60;
            start(JOB_GOOD);
        }
    }
    if (!net_up())
    {
        return;
    }
    if (!netSeen)
    {
        netSeen = true;
        // BLE/Zigbee waiting (boot gate, #327): the TLS work first, while the heap is still free; else as before
        const bool gate = !bootgate_open();
        s_next_check = now + (gate ? esp_random() % 10 : CHECK_DELAY_S + esp_random() % 60); // check at start (and retry after a failure)
        s_next_fs = s_fs_want ? now + (gate ? 0 : FS_DELAY_S) : INT64_MAX;
        s_next_parts = parts_wanted() ? now + (gate ? 0 : PARTS_DELAY_S) : INT64_MAX;
        s_boot_left = (systemCfg.updAutoCheck ? BOOT_CHECK : 0) | (s_fs_want ? BOOT_FS : 0) | (s_next_parts != INT64_MAX ? BOOT_PARTS : 0);
        s_boot_known = true;
        ESP_LOGI(TAG, "boot tls work: %s%s%s%s", s_boot_left & BOOT_CHECK ? "check " : "", s_boot_left & BOOT_FS ? "fs " : "",
                 s_boot_left & BOOT_PARTS ? "parts " : "", s_boot_left ? "" : "none");
    }
    if (fwu_busy() || ota_busy())
    {
        return;
    }
    auto_install();
    if (now >= s_next_fs)
    {
        if (start(JOB_FS))
        {
            s_next_fs = now + 60;
        }
    }
    else if (now >= s_next_parts && !s_fs_want && marked && app_confirmed()) // the web pages come first
    {
        if (start(JOB_PARTS))
        {
            s_next_parts = now + 60;
        }
    }
    else if (systemCfg.updAutoCheck)
    {
        start_scheduled(now);
    }
}

void fwu_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock)
    {
        ESP_LOGE(TAG, "no memory");
        return;
    }
    FILE *f = fopen(FSREV_FILE, "r");
    if (f)
    {
        if (fgets(s_fs_cur, sizeof(s_fs_cur), f))
        {
            s_fs_cur[strcspn(s_fs_cur, "\r\n ")] = '\0';
        }
        fclose(f);
    }
    s_st.fsStale = strcmp(s_fs_cur, XZG_FS_REV) != 0 || ota_fs_incomplete();
    s_fs_want = s_st.fsStale && fwul_rev_valid(XZG_FS_REV); // development builds have no release to fetch from
    if (s_st.fsStale)
    {
        ESP_LOGW(TAG, "fs %s, want %s%s", s_fs_cur[0] ? s_fs_cur : "unknown", XZG_FS_REV,
                 s_fs_want ? "" : " (dev build: no auto update)");
    }
    ldr_result_t res;
    ldr_get_result(&res);
    if (res.present && res.state == LDR_ST_OK && res.op == LDR_OP_RECOVER)
    {
        // the loader's text tells a restored release from a file sent through its page
        set_state(FWU_ERROR, strncmp(res.msg, "last good", 9) ? "the firmware kept crashing, another one was installed" : "the firmware kept crashing, the last good release is back");
    }
    else if (res.present && res.state != LDR_ST_OK)
    {
        char msg[80];
        snprintf(msg, sizeof(msg), "Loader: %.70s", res.state == LDR_ST_PENDING ? "did not start" : res.msg[0] ? res.msg : "install failed");
        set_state(FWU_ERROR, msg);
    }
    // A deliberate restart (settings, /app/boot ...) in the first seconds is not a failed boot; panics skip this hook
    esp_register_shutdown_handler(fwu_mark_valid_if_pending);
    const esp_timer_create_args_t args = {.callback = tick, .name = "fwu", .skip_unhandled_events = true};
    esp_timer_handle_t t;
    if (esp_timer_create(&args, &t) != ESP_OK || esp_timer_start_periodic(t, TICK_S * 1000000ULL) != ESP_OK)
    {
        ESP_LOGE(TAG, "timer failed");
    }
}
