// Migration bridge: boot_point_to_safe -> import settings -> network -> manifest + size check (no writes) -> warning + countdown (cancel ok)
// -> download+stage+verify (POINT OF NO RETURN) -> finisher.
// CONFIG_BRIDGE_DRY_RUN: no flash write except otadata/NVS "storage"; after the countdown it boots back to the legacy slot.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_flash.h"
#include "esp_system.h"
#include "esp_app_desc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "legacy_import.h"
#include "legacy_lfs.h"
#include "flash_plan.h"
#include "flash_writer.h"
#include "manifest.h"
#include "fetch.h"
#include "net.h"
#include "bridge.h"

#ifdef CONFIG_BRIDGE_DRY_RUN
#define DRY 1
#else
#define DRY 0
#endif
#define COUNTDOWN_S CONFIG_BRIDGE_COUNTDOWN_S

extern const uint8_t bl_start[] asm("_binary_bootloader_bin_start");
extern const uint8_t bl_end[] asm("_binary_bootloader_bin_end");
extern const uint8_t tbl_start[] asm("_binary_partition_table_bin_start");
extern const uint8_t tbl_end[] asm("_binary_partition_table_bin_end");

struct br_status g_br = {.countdown = -1, .legacy_ok = true};
static struct br_sm s_sm;
static uint32_t s_slot, s_bsize;
static cJSON *s_net, *s_hw;

static void msg(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void msg(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_br.msg, sizeof g_br.msg, fmt, ap);
    va_end(ap);
    printf("bridge: %s\n", g_br.msg);
}

static int slot_idx(uint32_t addr) { return addr == FP_LEG_APP0 ? 0 : 1; }

static void journal(enum fp_state st, uint32_t size, uint32_t crc)
{
    struct fp_jrec r = {.state = st, .running_slot = s_slot, .image_size = size, .staged_crc = crc, .reserved = {s_bsize, 0}};
    if (fw_journal_append(&r) != ESP_OK) printf("bridge: journal append %d failed\n", st);
}

/* ---- settings import: legacy namespaces stay intact; IDF blobs go to "storage" (same format as main/config.c) ---- */
static int put_blob(nvs_handle_t h, const char *key, const cJSON *j, char **summary)
{
    if (!j) return 0;
    char *s = cJSON_PrintUnformatted(j);
    if (!s) return -1;
    size_t len = strlen(s) + 1, rl = 0;
    int rc = -1;
    if (nvs_set_blob(h, key, s, len) == ESP_OK && nvs_commit(h) == ESP_OK && nvs_get_blob(h, key, NULL, &rl) == ESP_OK && rl == len) {
        char *rb = malloc(len);
        if (rb && nvs_get_blob(h, key, rb, &rl) == ESP_OK && !memcmp(rb, s, len)) rc = 0;   /* read-back */
        free(rb);
    }
    char *m = legacy_import_print_masked(j);
    if (m) {
        size_t o = *summary ? strlen(*summary) : 0, add = strlen(key) + strlen(m) + 4;
        char *n = realloc(*summary, o + add);
        if (n) { snprintf(n + o, add, "%s: %s\n", key, m); *summary = n; }
        free(m);
    }
    free(s);
    printf("bridge: storage/%s %s (%u bytes)\n", key, rc ? "WRITE FAILED" : "written+verified", (unsigned)len);
    return rc;
}

static bool do_import(void)
{
    struct legacy_import_result r;
    if (legacy_import_to_json(legacy_nvs_ops(), &r) != 0) { msg("legacy import failed"); return false; }
    if (!r.hw) {   /* 20240914 and older: board only in LittleFS /configHw.json (read-only mount) */
        static char hwtxt[1024];
        if (legacy_lfs_read_hw(hwtxt, sizeof hwtxt) > 0) r.hw = legacy_hw_from_json(hwtxt, legacy_nvs_ops());
    }
    nvs_handle_t h;
    if (nvs_open("storage", NVS_READWRITE, &h) != ESP_OK) { legacy_import_free(&r); msg("nvs storage open failed"); return false; }
    int bad = 0;
    bad |= put_blob(h, LEGACY_NS_NETWORK, r.network, &g_br.imported);
    bad |= put_blob(h, LEGACY_NS_SYSTEM, r.system, &g_br.imported);
    bad |= put_blob(h, LEGACY_NS_MQTT, r.mqtt, &g_br.imported);
    bad |= put_blob(h, LEGACY_NS_VPN, r.vpn, &g_br.imported);
    bad |= put_blob(h, LEGACY_NS_HW, r.hw, &g_br.imported);
    nvs_close(h);
    msg("imported %d of %d legacy keys%s", r.keys_found, r.keys_total, bad ? ", WRITE FAILED" : "");
    s_net = r.network; s_hw = r.hw;     /* kept for the network bring-up */
    r.network = r.hw = NULL;
    legacy_import_free(&r);
    return !bad;
}

static void write_marker(void)
{
    nvs_handle_t h;
    uint32_t ts = (uint32_t)time(NULL), rb = 0;
    if (nvs_open("storage", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u32(h, "migrated", ts);
    nvs_commit(h);
    nvs_get_u32(h, "migrated", &rb);
    nvs_close(h);
    printf("bridge: marker storage/migrated=%lu %s\n", (unsigned long)ts, rb == ts ? "ok" : "READ-BACK FAILED");
}

static void get_manifest_url(char *out, size_t n, bool *override)
{
    nvs_handle_t h;
    size_t l = n;
    *override = false;
    if (nvs_open("bridge", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_str(h, "manifest_url", out, &l) == ESP_OK && out[0]) *override = true;
        nvs_close(h);
    }
    if (!*override) strlcpy(out, CONFIG_BRIDGE_MANIFEST_URL, n);
}

static void warn_uart(void)
{
    printf("\n!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n"
           "!! %s\n!! %s\n"
           "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n\n", BR_WARN_EN, BR_WARN_RU);
}

/* finisher was interrupted after it started (table/bootloader written): continue from flash truth, never from scratch */
static void try_resume(void)
{
    struct fp_jrec j; int idx;
    if (fw_journal_read(&j, &idx) != ESP_OK || j.state < FP_ST_SAFE_SET || j.state >= FP_ST_DONE) return;
    printf("bridge: journal state %lu (finisher interrupted)\n", (unsigned long)j.state);
    if (DRY) { printf("bridge: DRY RUN: resume skipped\n"); return; }
    struct fp_plan p;
    if (fp_make_plan(j.running_slot, j.reserved[0], j.image_size, &p) != FP_OK) return;
    static uint8_t tbl[FP_TABLE_LEN], bl[64];
    struct fp_observed o = {.running_slot = esp_ota_get_running_partition()->address};
    esp_flash_read(NULL, tbl, FP_TABLE_ADDR, FP_TABLE_LEN);
    o.table = fp_table_classify(tbl, FP_TABLE_LEN);
    esp_flash_read(NULL, bl, FP_BOOT_ADDR, sizeof bl);
    o.bootloader_is_new = !memcmp(bl, bl_start, sizeof bl);
    uint32_t crc = 0;
    o.staged_crc_ok = fw_staged_crc(&p, &crc) == ESP_OK && crc == j.staged_crc;
    int from = fp_resume(j.state, &p, &o);
    printf("bridge: resume from state %d\n", from);
    if (from < FP_ST_SAFE_SET) return;
    warn_uart();
    esp_err_t e = fw_finish(&p, from, j.staged_crc, tbl_start, bl_start, bl_end - bl_start);
    printf("bridge: resume finisher failed: %s\n", esp_err_to_name(e));
}

static void terminal(void)
{
    enum br_act a = br_sm_action(&s_sm);
    g_br.countdown = -1;
    if (a == BR_ACT_BOOT_LEGACY) {
        int legacy = !slot_idx(s_slot);
        esp_err_t e = fw_otadata_select(legacy, FP_OTA_IMG_VALID);
        msg("%s: booting the legacy firmware (slot 0x%lx): %s", br_sm_name(s_sm.st), (unsigned long)(legacy ? FP_LEG_APP1 : FP_LEG_APP0),
            esp_err_to_name(e));
        if (e == ESP_OK) { vTaskDelay(pdMS_TO_TICKS(3000)); esp_restart(); }
    }
    msg("%s; staying in the bridge (reset to retry). %s", br_sm_name(s_sm.st), g_br.msg);
    for (;;) vTaskDelay(pdMS_TO_TICKS(60000));
}

void app_main(void)
{
    g_br.dry = DRY;
    br_sm_init(&s_sm, DRY);
    printf("bridge: XZG migration bridge %s%s\n", esp_app_get_description()->version, DRY ? " (DRY RUN)" : "");
    esp_err_t err = nvs_flash_init();   /* never erase: the NVS partition holds the legacy settings */
    if (err != ESP_OK) { msg("nvs_flash_init: %s", esp_err_to_name(err)); s_sm.st = BR_FAILED; terminal(); }

    try_resume();

    /* BOOT: precheck (table A, 4 MB, running slot) and point otadata at the bridge so a power loss reboots it */
    err = fw_precheck(&s_slot, &s_bsize);
    if (err == ESP_OK) err = fw_otadata_select(slot_idx(s_slot), FP_OTA_IMG_VALID);
    if (err == ESP_OK && !DRY) journal(FP_ST_PRECHECKED, 0, 0);
    if (err != ESP_OK) {
        s_slot = esp_ota_get_running_partition()->address;
        msg("precheck failed (%s): nothing written", esp_err_to_name(err));
    }
    g_br.st = br_sm_step(&s_sm, err == ESP_OK ? BR_EV_OK : BR_EV_FAIL);
    if (br_sm_terminal(s_sm.st)) terminal();

    /* IMPORT */
    g_br.st = br_sm_step(&s_sm, do_import() ? BR_EV_OK : BR_EV_FAIL);
    if (br_sm_terminal(s_sm.st)) terminal();

    /* NET (+ status page) */
    net_start(s_net, s_hw);
    web_start();
    while (!net_wait_ip(10000)) {
        if (g_br.cancel) { g_br.st = br_sm_step(&s_sm, BR_EV_CANCEL); terminal(); }
        g_br.st = br_sm_step(&s_sm, BR_EV_FAIL);
    }
    g_br.st = br_sm_step(&s_sm, BR_EV_OK);

    /* CHECK: manifest -> plan -> size probe. NO flash writes: cancel/failure here leaves the legacy firmware untouched */
    bool ovr;
    get_manifest_url(g_br.manifest_url, sizeof g_br.manifest_url, &ovr);
    static struct br_manifest m;
    static struct fp_plan plan;
    static char app_url[512], e[120];
    uint32_t crc = 0;
    while (s_sm.st == BR_CHECK) {
        if (g_br.cancel) { g_br.st = br_sm_step(&s_sm, BR_EV_CANCEL); break; }
        if (!net_wait_time(30000) && !ovr) printf("bridge: no SNTP time yet (TLS may fail)\n");
        bool ok = false;
        int pe = FP_OK;
        msg("fetching manifest %s%s", g_br.manifest_url, ovr ? " (runtime override)" : "");
        if (fetch_manifest(g_br.manifest_url, ovr, &m, e, sizeof e) != ESP_OK) msg("manifest: %s", e);
        else if (br_app_url(g_br.manifest_url, &m, app_url, sizeof app_url)) msg("app URL too long");
        else if ((pe = fp_make_plan(s_slot, s_bsize, m.app_size, &plan)) != FP_OK && !DRY)
            msg("no plan (%d) for slot 0x%lx, bridge %lu B, image %lu B", pe, (unsigned long)s_slot, (unsigned long)s_bsize, (unsigned long)m.app_size);
        else {
            if (pe != FP_OK) printf("bridge: DRY RUN: plan REJECTED (%d, bridge %lu B > limit 0x%x?) - a real run would stop here\n",
                                    pe, (unsigned long)s_bsize, FP_BRIDGE_MAX);
            strlcpy(g_br.version, m.version, sizeof g_br.version);
            snprintf(g_br.plan, sizeof g_br.plan, "bridge 0x%lx (%lu B), image %lu B -> 0x%x, staged %lu B via scratch 0x%x, legacy fallback %s",
                     (unsigned long)s_slot, (unsigned long)s_bsize, (unsigned long)m.app_size, FP_DEST,
                     (unsigned long)(plan.n_staged ? plan.staged[0].len : 0), FP_SCRATCH, plan.fallback_slot ? "kept" : "overwritten by staging");
            printf("bridge: plan: %s\n", g_br.plan);
            if (fetch_probe_app(app_url, ovr, &m, e, sizeof e) != ESP_OK) msg("app: %s", e);
            else { ok = true; msg("image %s found (%lu B), plan ok; nothing written yet", m.version, (unsigned long)m.app_size); }
        }
        g_br.st = br_sm_step(&s_sm, ok ? BR_EV_OK : BR_EV_FAIL);
        if (s_sm.st == BR_CHECK) vTaskDelay(pdMS_TO_TICKS(30000));
    }
    if (br_sm_terminal(s_sm.st)) terminal();

    /* COUNTDOWN with the big warning: the last moment to cancel (legacy firmware is still fully intact) */
    write_marker();
    warn_uart();
    for (int s = COUNTDOWN_S; s > 0 && !g_br.cancel; s--) {
        g_br.countdown = s;
        if (s % 5 == 0 || s <= 5) printf("bridge: POINT OF NO RETURN in %d s - cancel now to keep the old firmware  (%s)\n", s, BR_WARN_EN);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    g_br.countdown = -1;
    g_br.st = br_sm_step(&s_sm, g_br.cancel ? BR_EV_CANCEL : BR_EV_OK);
    if (br_sm_terminal(s_sm.st)) terminal();

    /* STAGE: POINT OF NO RETURN (cancel is ignored from here). Real mode with the bridge in app0 overwrites legacy app1. */
    msg("POINT OF NO RETURN: do not power off");
    while (s_sm.st == BR_STAGE) {
        g_br.cancel = false;
        if (!DRY) {
            journal(FP_ST_STAGING, m.app_size, 0);
            if (!plan.fallback_slot) s_sm.legacy_ok = g_br.legacy_ok = false;
        }
        msg("downloading %s (%lu B)%s", app_url, (unsigned long)m.app_size, DRY ? " [dry run: verify only, no flash write]" : "");
        bool ok = false;
        if (fetch_app(app_url, ovr, &m, DRY ? NULL : &plan, &crc, e, sizeof e) != ESP_OK) msg("app: %s", e);
        else {
            ok = true;
            if (!DRY) journal(FP_ST_STAGED, m.app_size, crc);
            msg("image %s verified (SHA-256, size, header)%s", m.version, DRY ? "" : ", staged");
        }
        g_br.st = br_sm_step(&s_sm, ok ? BR_EV_OK : BR_EV_FAIL);
        if (s_sm.st == BR_STAGE) vTaskDelay(pdMS_TO_TICKS(10000));
    }
    if (s_sm.st == BR_DRY_DONE) {
        printf("bridge: DRY RUN: would finish (plan above; table %u B, bootloader %u B embedded)\n",
               (unsigned)(tbl_end - tbl_start), (unsigned)(bl_end - bl_start));
    }
    if (s_sm.st != BR_FINISH) terminal();

    /* FINISH: safe otadata target, then the IRAM finisher (does not return on success) */
    warn_uart();
    err = plan.fallback_slot ? fw_otadata_select(0, FP_OTA_IMG_VALID) : ESP_OK;   /* legacy app0 while the bridge is overwritten */
    if (err == ESP_OK) {
        journal(FP_ST_SAFE_SET, m.app_size, crc);
        err = fw_finish(&plan, FP_ST_SAFE_SET, crc, tbl_start, bl_start, bl_end - bl_start);
    }
    msg("finisher failed (%s), rolled back", esp_err_to_name(err));
    g_br.st = br_sm_step(&s_sm, BR_EV_FAIL);
    terminal();
}
