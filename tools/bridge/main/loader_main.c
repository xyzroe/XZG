// LOADER profile entry (plan v3 §3): factory partition. No command + valid ota_0 -> boot it;
// otherwise bring the network up, run the NVS "ldr" command (§6) or wait in recovery (web upload).
#include "loader.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "esp_app_desc.h"
#include "psa/crypto.h"
#include "cJSON.h"
#include "net.h"
#include "manifest.h"
#include "http_open.h"
#include "certs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define BOUNCE_MAX 3
struct ldr_status g_ldr;
RTC_NOINIT_ATTR static uint32_t s_rtc_magic, s_bounce;

void ldr_msg(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_ldr.msg, sizeof g_ldr.msg, fmt, ap);
    va_end(ap);
}

static const esp_partition_t *ota0(void)
{
    return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, NULL);
}

/* crash-loop recovery: count panic/WDT resets in RTC memory; >= BOUNCE_MAX -> stay in recovery */
static void bounce_check(void)
{
    esp_reset_reason_t r = esp_reset_reason();
    if (s_rtc_magic != 0x4C445231u || r == ESP_RST_POWERON) { s_rtc_magic = 0x4C445231u; s_bounce = 0; }
    if (r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT) s_bounce++;
    if (s_bounce >= BOUNCE_MAX) g_ldr.recovery = true;
}

/* Cheapest robust FS check: littlefs keeps its superblock (with the "littlefs" magic at byte 8) in the metadata pair
   at blocks 0/1, so every valid image (ours, or an older device's existing FS) has it in one of the two; an erased or
   foreign partition does not. No marker written by the loader is needed, so pre-existing FS images pass. */
bool ldr_fs_ok(void)
{
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x83, NULL);
    char m[8];
    g_ldr.fs = false;
    for (int b = 0; p && b < 2 && !g_ldr.fs; b++)
        g_ldr.fs = esp_partition_read(p, b * 4096 + 8, m, 8) == ESP_OK && !memcmp(m, "littlefs", 8);
    return g_ldr.fs;
}

/* ota_0 bootable: not ABORTED, image verifies (esp_ota_set_boot_partition runs esp_image_verify) */
static bool boot_app(bool force)
{
    const esp_partition_t *p = ota0();
    esp_ota_img_states_t st;
    if (!p) return false;
    if (!force && esp_ota_get_state_partition(p, &st) == ESP_OK && st == ESP_OTA_IMG_ABORTED) return false;
    if (!force && !ldr_fs_ok()) return false;   /* app is useless without its FS: only "Boot anyway" overrides */
    if (esp_ota_set_boot_partition(p) != ESP_OK) return false;
    s_bounce = 0;
    esp_restart();
    return true;
}

esp_err_t ldr_install(ldr_read_cb cb, void *ctx, uint32_t size, const uint8_t *sha, char *err, int errlen)
{
    static uint8_t buf[4096];
    const esp_partition_t *p = ota0();
    esp_ota_handle_t oh = 0;
    psa_hash_operation_t hs = PSA_HASH_OPERATION_INIT;
    esp_err_t e = ESP_FAIL;
    if (!p || (size && size > p->size)) { snprintf(err, errlen, "image does not fit"); return ESP_ERR_INVALID_SIZE; }
    g_ldr.busy = true; g_ldr.failed = false; g_ldr.done = 0; g_ldr.total = size;
    if (!g_ldr.ph) g_ldr.ph = 'w';
    psa_hash_setup(&hs, PSA_ALG_SHA_256);
    for (;;) {
        int n = 0, k;
        while (n < (int)sizeof buf && (k = cb(ctx, buf + n, sizeof buf - n)) > 0) n += k;
        if (n == 0) break;
        if (!oh) {   /* first block: header check before anything is erased */
            const char *w = br_image_check(buf, n, BR_PROJECT_DEF);
            if (w) { snprintf(err, errlen, "%s", w); goto out; }
            if (esp_ota_begin(p, OTA_WITH_SEQUENTIAL_WRITES, &oh) != ESP_OK) { snprintf(err, errlen, "ota begin"); goto out; }
        }
        if (esp_ota_write(oh, buf, n) != ESP_OK) { snprintf(err, errlen, "flash write"); goto out; }
        psa_hash_update(&hs, buf, n);
        g_ldr.done += n;
        if (n < (int)sizeof buf) break;
    }
    if (!oh || (size && g_ldr.done != size)) { snprintf(err, errlen, "short image %lu", (unsigned long)g_ldr.done); goto out; }
    uint8_t got[32]; size_t gl;
    psa_hash_finish(&hs, got, sizeof got, &gl);
    if (sha && memcmp(got, sha, 32)) { snprintf(err, errlen, "SHA-256 mismatch"); goto out; }
    g_ldr.ph = 'c';
    e = esp_ota_end(oh);   /* esp_image_verify */
    oh = 0;
    if (e != ESP_OK) snprintf(err, errlen, "image verify failed");
out:
    if (oh) esp_ota_abort(oh);
    psa_hash_abort(&hs);
    g_ldr.busy = false;
    g_ldr.failed = e != ESP_OK;
    g_ldr.ph = e == ESP_OK ? 'o' : 0;
    return e;
}

static int http_rd(void *ctx, uint8_t *b, int max) { return esp_http_client_read(ctx, (char *)b, max); }

static esp_err_t install_url(const char *url, uint32_t size, const uint8_t *sha, char *err, int errlen)
{
    int64_t len = 0;
    g_ldr.ph = 'd'; g_ldr.failed = false;
    esp_http_client_handle_t h = http_open(url, sha != NULL, &len, err, errlen);   /* http only with a SHA-256 */
    if (!h) { g_ldr.ph = 0; g_ldr.failed = true; return ESP_FAIL; }
    esp_err_t e = ldr_install(http_rd, h, size ? size : (len > 0 ? (uint32_t)len : 0), sha, err, errlen);
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return e;
}

static cJSON *load_blob(nvs_handle_t h, const char *key)
{
    size_t len = 0;
    cJSON *j = NULL;
    if (nvs_get_blob(h, key, NULL, &len) != ESP_OK || len < 2) return NULL;
    char *b = malloc(len);
    if (b && nvs_get_blob(h, key, b, &len) == ESP_OK) j = cJSON_Parse(b);
    free(b);
    return j;
}

static void set_result(nvs_handle_t h, uint8_t state, esp_err_t e)
{
    nvs_set_u8(h, "state", state);
    nvs_set_i32(h, "err", e);
    nvs_set_str(h, "msg", g_ldr.msg);
    nvs_commit(h);
}

/* §6 op 1: 3 attempts (5/30/120 s), then recovery with a retry every 10 min while there is no valid app */
static void run_url(nvs_handle_t h, bool last)
{
    static char url[257];
    uint8_t sha[32], tries = 0;
    uint32_t size = 0;
    size_t l = sizeof url, sl = sizeof sha;
    if (nvs_get_str(h, last ? "last_url" : "url", url, &l) != ESP_OK) { ldr_msg("no url"); return; }
    bool has_sha = nvs_get_blob(h, last ? "last_sha" : "sha", sha, &sl) == ESP_OK && sl == 32;
    nvs_get_u32(h, last ? "last_size" : "size", &size);
    static const uint16_t backoff[] = {5, 30, 120, 600};
    for (int i = 0;; i++) {
        char err[80] = "";
        nvs_set_u8(h, "tries", ++tries);
        set_result(h, 1, 0);
        ldr_msg("downloading (attempt %d)", i + 1);
        esp_err_t e = install_url(url, size, has_sha ? sha : NULL, err, sizeof err);
        if (e == ESP_OK) {
            ldr_msg("installed");
            nvs_set_str(h, "last_url", url);
            if (has_sha) nvs_set_blob(h, "last_sha", sha, 32);
            if (size) nvs_set_u32(h, "last_size", size);
            nvs_erase_key(h, "op");
            set_result(h, 2, 0);
            boot_app(false);   /* FS missing -> stay (page offers the FS upload) */
            ldr_msg("installed; filesystem missing");
        }
        ldr_msg("failed: %s", err);
        set_result(h, 3, e);
        if (i >= 2) g_ldr.recovery = true;
        for (int s = backoff[i < 3 ? i : 3]; s > 0 && !g_ldr.req; s--) vTaskDelay(pdMS_TO_TICKS(1000));
        if (g_ldr.req) return;
    }
}

void app_main(void)
{
    nvs_handle_t h = 0, st;
    uint8_t ver = 0, op = 0;
    bounce_check();
    nvs_flash_init();   /* never erased here: it holds the app settings */
    if (nvs_open("ldr", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "lproto", LDR_PROTO);
        nvs_set_str(h, "lver", esp_app_get_description()->version);
        nvs_get_u8(h, "ver", &ver);
        nvs_get_u8(h, "op", &op);
        nvs_commit(h);
    }
    esp_app_desc_t ad;
    g_ldr.app = ota0() && esp_ota_get_partition_description(ota0(), &ad) == ESP_OK;
    ldr_fs_ok();
    if (op && ver > LDR_PROTO) { ldr_msg("command protocol %u not supported", ver); op = 0; g_ldr.recovery = true; }
    if (!op && !g_ldr.recovery) boot_app(false);
    if (!op) { g_ldr.recovery = true; ldr_msg(g_ldr.app && !ldr_fs_ok() ? "filesystem missing" : "no bootable app"); }

    g_http_roots = certs_load();   /* roots ONLY from the certs partition; NULL -> https refused, http+SHA/upload still work */
    cJSON *net = NULL, *hw = NULL;
    if (nvs_open("storage", NVS_READONLY, &st) == ESP_OK) {
        net = load_blob(st, "network-config");
        hw = load_blob(st, "hw-config");
        nvs_close(st);
    }
    net_start(net, hw);
    ldr_web_start();
    net_wait_ip(60000);
    if (op == LDR_OP_APP_URL) run_url(h, false);
    else if (op == LDR_OP_APP_UPLOAD) ldr_msg("waiting for upload");
    for (;;) {   /* recovery: web upload, "reinstall last", "boot anyway" */
        int r = g_ldr.req;
        g_ldr.req = LDR_REQ_NONE;
        if (r == LDR_REQ_BOOT) boot_app(true);   /* explicit "Boot anyway" */
        if (r == LDR_REQ_AUTO && !boot_app(false)) ldr_msg(g_ldr.fs ? "app not bootable" : "filesystem missing");
        if (r == LDR_REQ_REINSTALL) run_url(h, true);
        if (r == LDR_REQ_RESTART) { vTaskDelay(pdMS_TO_TICKS(500)); esp_restart(); }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}
