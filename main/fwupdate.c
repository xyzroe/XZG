// GitHub firmware/filesystem updater, see docs/OTA_UPDATE.md.
// A 5 s esp_timer tick decides what is due; the work runs in a short-lived task (its stack is only needed then).
#include "fwupdate.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "config.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "fwupdate_logic.h"
#include "nvs.h"
#include "ota.h"
#include "psa/crypto.h"
#include "timesync.h"
#include "uarts.h"
#include "zb_ctl.h"

#define FSREV_FILE "/fs_data/fsrev.txt"
#define NVS_NS "fwu"
#define LEGACY_VARIANT "esp32" // also at the top level of the manifest; releases before "variants" have only this one

#define TASK_STACK 10240
#define TICK_S 5
#define MARK_VALID_S 30
#define FS_DELAY_S 10       // after the network is up
#define CHECK_DELAY_S 120   // same
#define CHECK_PERIOD_S 86400
#define CHECK_RETRY_S 3600
#define FS_MAX_TRIES 3
#define MANIFEST_MAX 4096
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
    JOB_FS
} job_t;

typedef enum
{
    RES_OK,
    RES_RETRY, // network, memory, device busy: worth retrying
    RES_BAD    // release missing or invalid: counts as a failed attempt
} res_t;

typedef struct
{
    char file[64];
    uint32_t size; // app: 0 = cannot be installed over the network on this board (one app slot)
    uint8_t sha[32];
} asset_t;

typedef struct
{
    uint32_t ts;
    char version[40];
    char tag[40];
    char url[128];
    char notes[208];
    char fsRev[48];
    asset_t app, fs;
} manifest_t;

static SemaphoreHandle_t s_lock; // s_st, s_job, s_app
static fwu_status_t s_st;
static job_t s_job;
static char s_want_tag[40]; // release to check on the next JOB_CHECK, "" = latest
static asset_t s_app; // app asset of the available release
static char s_fs_cur[48];
static void (*volatile s_listener)(void);

// Schedule, uptime seconds
static volatile int64_t s_next_check = INT64_MAX, s_next_fs = INT64_MAX;
static volatile bool s_fs_reset; // manual check: forget the failed FS attempts
static bool s_fs_want;
static unsigned s_fs_fails;

static int64_t up_s(void) { return esp_timer_get_time() / 1000000; }
static void lock(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

const char *fwu_state_name(fwu_state_t s)
{
    static const char *const names[] = {"idle", "checking", "downloading_fw", "downloading_fs", "rebooting", "error"};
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

bool fwu_busy(void) { return s_job != JOB_NONE; }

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

// ---------- NVS: release tag of the last install, failed FS attempts for one XZG_FS_REV ----------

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

static void nvs_save_tag(const char *tag)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK)
    {
        nvs_set_str(h, "tag", tag);
        nvs_commit(h);
        nvs_close(h);
    }
}

static uint8_t fs_tries(void)
{
    nvs_handle_t h;
    uint8_t n = 0;
    char rev[48] = "";
    size_t len = sizeof(rev);
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK)
    {
        if (nvs_get_str(h, "fsRev", rev, &len) == ESP_OK && strcmp(rev, XZG_FS_REV) == 0)
        {
            nvs_get_u8(h, "fsTry", &n);
        }
        nvs_close(h);
    }
    return n;
}

static void fs_tries_set(uint8_t n)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK)
    {
        nvs_set_str(h, "fsRev", XZG_FS_REV);
        nvs_set_u8(h, "fsTry", n);
        nvs_commit(h);
        nvs_close(h);
    }
}

// ---------- HTTPS ----------

// GET following redirects (a new TLS connection each, https only). On RES_OK the body is ready to read.
static res_t http_get(const char *url, esp_http_client_handle_t *out, int64_t *len, char *err, size_t errSize)
{
    *out = NULL;
    esp_http_client_config_t cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .buffer_size = 1024,
        .buffer_size_tx = 2048, // the CDN redirect target is ~1 KB long
        .keep_alive_enable = true,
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
        esp_err_t e = esp_http_client_open(hc, 0);
        if (e != ESP_OK)
        {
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
        e = esp_http_client_set_redirection(hc);
        esp_http_client_close(hc);
        if (e != ESP_OK)
        {
            snprintf(err, errSize, "bad redirect: %s", esp_err_to_name(e));
            break;
        }
        strlcpy(err, "too many redirects", errSize);
    }
    esp_http_client_cleanup(hc);
    return res;
}

static bool json_str(const cJSON *o, const char *key, char *out, size_t size)
{
    const cJSON *i = cJSON_GetObjectItem(o, key);
    if (!cJSON_IsString(i))
    {
        return false;
    }
    fwul_copy_utf8(out, i->valuestring, size);
    return strlen(i->valuestring) < size;
}

static bool json_asset(const cJSON *o, uint32_t min, uint32_t max, asset_t *a)
{
    const cJSON *size = cJSON_GetObjectItem(o, "size"), *sha = cJSON_GetObjectItem(o, "sha256");
    if (!json_str(o, "file", a->file, sizeof(a->file)) || !fwul_file_valid(a->file, sizeof(a->file)) || !cJSON_IsNumber(size) || size->valuedouble < min || size->valuedouble > max || !cJSON_IsString(sha))
    {
        return false;
    }
    a->size = (uint32_t)size->valuedouble;
    return fwul_sha_parse(sha->valuestring, a->sha);
}

static const char *manifest_parse(const char *body, manifest_t *m)
{
    cJSON *j = cJSON_Parse(body);
    if (!j)
    {
        return "manifest: not JSON";
    }
    const char *err = NULL;
    const cJSON *schema = cJSON_GetObjectItem(j, "schema"), *ts = cJSON_GetObjectItem(j, "ts");
    // Only the files of this image's own variant: another one would replace it with e.g. a firmware without Zigbee
    const cJSON *v = cJSON_GetObjectItem(cJSON_GetObjectItem(j, "variants"), XZG_VARIANT);
    if (!v && strcmp(XZG_VARIANT, LEGACY_VARIANT) == 0)
    {
        v = j;
    }
    const cJSON *fs = cJSON_GetObjectItem(v, "fs");
    const esp_partition_t *app = esp_ota_get_next_update_partition(NULL);
    if (app == esp_ota_get_running_partition())
    {
        app = NULL;
    }
    const esp_partition_t *fsp = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "littlefs");
    char chip[12];
    if (!cJSON_IsNumber(schema) || schema->valueint != 1)
    {
        err = "manifest: unknown schema";
    }
    else if (!v)
    {
        err = "this release has no image for this board";
    }
    else if (!json_str(v, "chip", chip, sizeof(chip)) || strcmp(chip, CONFIG_IDF_TARGET) != 0)
    {
        err = "manifest: wrong chip";
    }
    else if (!cJSON_IsNumber(ts) || ts->valuedouble <= 0 || ts->valuedouble > UINT32_MAX || !json_str(j, "version", m->version, sizeof(m->version)) ||
             !json_str(j, "tag", m->tag, sizeof(m->tag)) || !fwul_tag_valid(m->tag, sizeof(m->tag)))
    {
        err = "manifest: bad version data";
    }
    else if (app && !json_asset(cJSON_GetObjectItem(v, "app"), 64 * 1024, app->size, &m->app))
    {
        err = "manifest: bad app entry";
    }
    else if (!fsp || !json_asset(fs, 8192, fsp->size, &m->fs) || !json_str(fs, "rev", m->fsRev, sizeof(m->fsRev)))
    {
        err = "manifest: bad fs entry";
    }
    else
    {
        m->ts = (uint32_t)ts->valuedouble;
        if (!json_str(j, "url", m->url, sizeof(m->url)) || strncmp(m->url, "https://", 8) != 0)
        {
            m->url[0] = '\0';
        }
        json_str(j, "notes", m->notes, sizeof(m->notes)); // optional, may be cut
    }
    cJSON_Delete(j);
    return err;
}

static void release_url(char *out, size_t size, const char *tag, const char *file)
{
    if (tag)
    {
        snprintf(out, size, "https://github.com/%s/releases/download/%s/%s", FWU_DEFAULT_REPO, tag, file);
    }
    else
    {
        snprintf(out, size, "https://github.com/%s/releases/latest/download/%s", FWU_DEFAULT_REPO, file);
    }
}

// tag NULL = latest release
static res_t manifest_fetch(const char *tag, manifest_t *m, char *err, size_t errSize)
{
    char url[192];
    memset(m, 0, sizeof(*m));
    release_url(url, sizeof(url), tag, "manifest.json");
    esp_http_client_handle_t hc;
    int64_t len;
    res_t res = http_get(url, &hc, &len, err, errSize);
    if (res != RES_OK)
    {
        return res;
    }
    char *body = malloc(MANIFEST_MAX + 1);
    int got = 0, n = 0;
    if (body)
    {
        while (got < MANIFEST_MAX && (n = esp_http_client_read(hc, body + got, MANIFEST_MAX - got)) > 0)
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
    if (len > MANIFEST_MAX || got >= MANIFEST_MAX)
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
static bool flash_matches(const esp_partition_t *p, const asset_t *a, uint8_t *buf)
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

// Streams one asset. IMG_UNKNOWN: hash only; otherwise the flash is written and, after the hash matched, finished.
// Any failure aborts the writer, so an incomplete app never becomes the boot partition.
static res_t download(const char *tag, const asset_t *a, img_type_t type, char *err, size_t errSize)
{
    char url[192];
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
        got += n;
        set_progress(got, a->size);
    }
    if (psa_hash_verify(&op, a->sha, sizeof(a->sha)) != PSA_SUCCESS)
    {
        strlcpy(err, "SHA-256 mismatch", errSize);
        res = RES_BAD;
        goto out;
    }
    if (type == IMG_FS && !flash_matches(w.part, a, buf))
    {
        strlcpy(err, "flash verification failed", errSize);
        goto out;
    }
    if (type != IMG_UNKNOWN && (e = ota_writer_finish(&w)) != ESP_OK)
    {
        snprintf(err, errSize, "image validation failed: %s", esp_err_to_name(e));
        res = RES_BAD;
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

static void job_check(manifest_t *m)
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
        bool avail = s_st.available;
        unlock();
        ESP_LOGI(TAG, "latest release %s%s", m->tag, avail ? " (newer)" : "");
    }
    s_next_check = r == RES_OK ? INT64_MAX : up_s() + CHECK_RETRY_S + esp_random() % 1800;
    set_state(r == RES_OK ? FWU_IDLE : FWU_ERROR, err);
}

// The caller (fwu_install) holds the OTA lock and has set the state
static void job_install(void)
{
    char err[80] = "", tag[40];
    asset_t a;
    notify();
    lock();
    strlcpy(tag, s_st.tag, sizeof(tag));
    a = s_app;
    unlock();
    ESP_LOGW(TAG, "install %s", tag);
    if (download(tag, &a, IMG_APP, err, sizeof(err)) == RES_OK)
    {
        nvs_save_tag(tag);
        reboot();
    }
    ota_unlock();
    set_state(FWU_ERROR, err);
}

// Finds the release whose filesystem this firmware expects: tag of the last install, else the tag of this build
static res_t fs_manifest(manifest_t *m, char *err, size_t errSize)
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
            if (strcmp(m->fsRev, XZG_FS_REV) == 0)
            {
                return RES_OK;
            }
            strlcpy(err, "release has another filesystem revision", errSize);
            res = RES_BAD;
        }
    }
    return res;
}

static void job_fs(manifest_t *m)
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
    if (radio_busy() || !ota_trylock())
    {
        s_next_fs = up_s() + 60;
        return;
    }
    set_state(FWU_DOWNLOADING_FS, "");
    notify();
    res_t r = fs_manifest(m, err, sizeof(err));
    // Pass 1 checks the file before the old filesystem is erased; pointless when that is already gone
    if (r == RES_OK && !ota_fs_incomplete())
    {
        r = download(m->tag, &m->fs, IMG_UNKNOWN, err, sizeof(err));
        set_progress(0, 1);
    }
    bool counted = r == RES_BAD;
    if (r == RES_OK)
    {
        counted = true;
        fs_tries_set(tries + 1); // before the erase: survives a crash or power loss
        r = download(m->tag, &m->fs, IMG_FS, err, sizeof(err));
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
    ota_unlock();
    s_fs_fails++;
    s_next_fs = counted && tries + 1 >= FS_MAX_TRIES ? INT64_MAX : up_s() + fwul_backoff_s(s_fs_fails);
    snprintf(msg, sizeof(msg), "FS: %.74s", err);
    set_state(FWU_ERROR, msg);
}

static void worker(void *arg)
{
    job_t job = (job_t)(intptr_t)arg;
    manifest_t *m = job == JOB_INSTALL ? NULL : malloc(sizeof(*m));
    if (job == JOB_INSTALL)
    {
        job_install();
    }
    else if (!m)
    {
        // push the schedule back, or the tick would restart the job every 5 s
        *(job == JOB_FS ? &s_next_fs : &s_next_check) = up_s() + 600;
        set_state(FWU_ERROR, "no memory");
    }
    else if (job == JOB_CHECK)
    {
        job_check(m);
    }
    else
    {
        job_fs(m);
    }
    free(m);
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
        why = !s_st.available ? "no update available" : !s_app.size ? "one app slot: update over USB" : !ota_trylock() ? "another update is running" : NULL;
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
    esp_netif_t *n = esp_netif_get_default_netif();
    esp_netif_ip_info_t ip = {0};
    return n && esp_netif_get_ip_info(n, &ip) == ESP_OK && ip.ip.addr;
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
    unlock();
    if (failed && s_next_check != INT64_MAX)
    {
        return; // the check is repeated later the same day
    }
    s_auto_pending = false;
    const char *why;
    if (go && systemCfg.updAutoInst)
    {
        ESP_LOGW(TAG, "auto install");
        if (!fwu_install(&why))
        {
            ESP_LOGW(TAG, "%s", why);
        }
    }
}

static void tick(void *arg)
{
    static bool marked, netSeen;
    int64_t now = up_s();
    if (!marked && now >= MARK_VALID_S)
    {
        marked = true;
        fwu_mark_valid_if_pending();
    }
    if (!net_up())
    {
        return;
    }
    if (!netSeen)
    {
        netSeen = true;
        s_next_check = now + CHECK_DELAY_S + esp_random() % 60; // check at start (and retry after a failure)
        s_next_fs = s_fs_want ? now + FS_DELAY_S : INT64_MAX;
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
    else if (systemCfg.updAutoCheck && start_scheduled(now))
    {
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
    // A deliberate restart (settings, /app/boot ...) in the first seconds is not a failed boot; panics skip this hook
    esp_register_shutdown_handler(fwu_mark_valid_if_pending);
    const esp_timer_create_args_t args = {.callback = tick, .name = "fwu", .skip_unhandled_events = true};
    esp_timer_handle_t t;
    if (esp_timer_create(&args, &t) != ESP_OK || esp_timer_start_periodic(t, TICK_S * 1000000ULL) != ESP_OK)
    {
        ESP_LOGE(TAG, "timer failed");
    }
}
