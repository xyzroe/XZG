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
#include "payload.h"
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
#include "recovery.h"

#ifdef CONFIG_BRIDGE_DRY_RUN
#define DRY 1
#else
#define DRY 0
#endif
#define COUNTDOWN_S CONFIG_BRIDGE_COUNTDOWN_S

/* new bootloader + partition table (embedded zlib-compressed, see payload.c); NULL on OOM / corrupt payload */
static bool payload_load(uint8_t **tbl, uint8_t **bl, size_t *bl_len)
{
    size_t tl = 0;
    *tbl = payload_table(&tl);
    *bl = payload_bootloader(bl_len);
    if (*tbl && *bl && tl == FP_TABLE_LEN) return true;
    free(*tbl); free(*bl); *tbl = *bl = NULL;
    return false;
}

struct br_status g_br = {.countdown = -1, .legacy_ok = true};
static struct br_sm s_sm;
static uint32_t s_slot, s_bsize;
static struct fp_jrec s_j;          /* journal at boot */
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

/* marker present (storage/migrated, u32) -> the migration already ran: legacy namespaces may be erased */
static bool marker_present(void)
{
    nvs_handle_t h;
    uint32_t v;
    bool ok = false;
    if (nvs_open("storage", NVS_READONLY, &h) == ESP_OK) {
        ok = nvs_get_u32(h, "migrated", &v) == ESP_OK;
        nvs_close(h);
    }
    return ok;
}

static cJSON *load_blob(nvs_handle_t h, const char *key)
{
    size_t len = 0;
    if (nvs_get_blob(h, key, NULL, &len) != ESP_OK || len < 2) return NULL;
    char *b = malloc(len);
    cJSON *j = NULL;
    if (b && nvs_get_blob(h, key, b, &len) == ESP_OK) j = cJSON_Parse(b);
    free(b);
    return j;
}

/* import skipped: take the network/hw blobs for the bring-up from storage (already migrated) */
static bool skip_import(void)
{
    nvs_handle_t h;
    if (nvs_open("storage", NVS_READONLY, &h) == ESP_OK) {
        s_net = load_blob(h, LEGACY_NS_NETWORK);
        s_hw = load_blob(h, LEGACY_NS_HW);
        nvs_close(h);
    }
    msg("import skipped (already migrated)");
    return true;
}

/* one-shot cleanup right before the finisher (legacy is unusable here; idempotent after a reset) */
static void erase_legacy(void)
{
    int n = legacy_erase_legacy_namespaces();
    msg("legacy settings erase: %s", n ? "FAILED (continuing, harmless leftovers)" : "done");
    printf("bridge: ERASE_LEGACY %s\n", n ? "failed" : "ok");
}

static bool do_import(void)
{
    if (!legacy_import_allowed(marker_present())) return skip_import();
    struct legacy_import_result r;
    if (legacy_import_to_json(legacy_nvs_ops(), &r) != 0) { msg("legacy import failed"); return false; }
    if (!r.hw) {   /* 20240914 and older: board only in LittleFS /configHw.json (read-only mount) */
        static char hwtxt[1024];
        if (legacy_lfs_read_hw(hwtxt, sizeof hwtxt) > 0) r.hw = legacy_hw_from_json(hwtxt, legacy_nvs_ops());
    }
    cJSON *cand = NULL;
    if (r.hw) {   /* name unknown to boards.json (legacy "Multi_N"): pin-matching boards become candidates */
        char *bjs = payload_boards_json(NULL);
        cJSON *bj = bjs ? cJSON_Parse(bjs) : NULL;
        free(bjs);
        cand = legacy_hw_resolve(r.hw, bj);
        cJSON_Delete(bj);
    }
    nvs_handle_t h;
    if (nvs_open("storage", NVS_READWRITE, &h) != ESP_OK) { cJSON_Delete(cand); legacy_import_free(&r); msg("nvs storage open failed"); return false; }
    int bad = 0;
    bad |= put_blob(h, LEGACY_NS_NETWORK, r.network, &g_br.imported);
    bad |= put_blob(h, LEGACY_NS_SYSTEM, r.system, &g_br.imported);
    bad |= put_blob(h, LEGACY_NS_MQTT, r.mqtt, &g_br.imported);
    bad |= put_blob(h, LEGACY_NS_VPN, r.vpn, &g_br.imported);
    bad |= put_blob(h, LEGACY_NS_HW, r.hw, &g_br.imported);
    bad |= put_blob(h, "hw-cand", cand, &g_br.imported);
    cJSON_Delete(cand);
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
    uint8_t *new_tbl, *new_bl; size_t new_bl_len;
    if (!payload_load(&new_tbl, &new_bl, &new_bl_len)) { printf("bridge: resume: embedded payload unavailable\n"); return; }
    o.bootloader_is_new = !memcmp(bl, new_bl, sizeof bl);
    uint32_t crc = 0;
    o.staged_crc_ok = fw_staged_crc(&p, &crc) == ESP_OK && crc == j.staged_crc;
    int from = fp_resume(j.state, &p, &o);
    printf("bridge: resume from state %d\n", from);
    if (from < FP_ST_SAFE_SET) { free(new_tbl); free(new_bl); return; }
    warn_uart();
    erase_legacy();
    esp_err_t e = fw_finish(&p, from, j.staged_crc, new_tbl, new_bl, new_bl_len);
    free(new_tbl); free(new_bl);
    printf("bridge: resume finisher failed: %s\n", esp_err_to_name(e));
}

/* ---- post-rollback recovery (migration finished, new fw in app1 reset before it was marked valid -> bootloader chose app0) ---- */
static void bounce_store(uint8_t v)
{
    nvs_handle_t h;
    if (nvs_open("bridge", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "bounce", v);
    nvs_commit(h);
    nvs_close(h);
}

static uint8_t bounce_load(void)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open("bridge", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "bounce", &v); nvs_close(h); }
    return v;
}

/* bounce reset + otadata -> app1 NEW + restart (real mode); dry run: only logs. Returns only on failure / dry run. */
static void boot_main(enum br_rec_req req)
{
    struct br_rec_out o;
    br_rec_after(req, &o);
    if (DRY) { msg("DRY RUN: would set bounce=%u and boot the main firmware (app1, NEW)", o.bounce); return; }
    bounce_store(o.bounce);
    esp_err_t e = fw_otadata_select(o.slot, o.ota_state);
    msg("booting the main firmware (app1 0x%x): %s", FP_DEST, esp_err_to_name(e));
    if (e == ESP_OK) { vTaskDelay(pdMS_TO_TICKS(1500)); esp_restart(); }
}

/* download -> verify -> write ONLY the app image into app1 (no table/bootloader/legacy work). Idempotent: otadata keeps
   pointing to app0 (= this bridge) until the image is written and SHA-256 verified, so a power loss returns here. */
static void reinstall(void)
{
    static struct br_manifest m;
    static struct fp_plan p;
    static char app_url[512], e[120];
    bool ovr;
    uint32_t crc = 0;
    get_manifest_url(g_br.manifest_url, sizeof g_br.manifest_url, &ovr);
    if (!net_wait_time(30000) && !ovr) printf("bridge: no SNTP time yet (TLS may fail)\n");
    msg("fetching manifest %s%s", g_br.manifest_url, ovr ? " (runtime override)" : "");
    if (fetch_manifest(g_br.manifest_url, ovr, &m, e, sizeof e) != ESP_OK) { msg("manifest: %s", e); return; }
    if (br_app_url(g_br.manifest_url, &m, app_url, sizeof app_url)) { msg("app URL too long"); return; }
    if (br_rec_plan(m.app_size, &p) != FP_OK) { msg("image %lu B does not fit app1", (unsigned long)m.app_size); return; }
    strlcpy(g_br.version, m.version, sizeof g_br.version);
    if (fetch_probe_app(app_url, ovr, &m, e, sizeof e) != ESP_OK) { msg("app: %s", e); return; }
    if (!DRY) {
        esp_err_t oe = fw_otadata_select(0, FP_OTA_IMG_VALID);   /* app0 = bridge while app1 is incomplete */
        if (oe != ESP_OK) { msg("otadata -> bridge failed: %s", esp_err_to_name(oe)); return; }
    }
    msg("downloading %s (%lu B) -> app1 0x%x%s", app_url, (unsigned long)m.app_size, FP_DEST, DRY ? " [dry run: verify only, no flash write]" : "");
    if (fetch_app(app_url, ovr, &m, DRY ? NULL : &p, &crc, e, sizeof e) != ESP_OK) { msg("app: %s", e); return; }
    msg("image %s verified (SHA-256, size, header, read-back)%s", m.version, DRY ? " [dry run]" : ", written to app1");
    boot_main(BR_REQ_REINSTALL);
}

/* called before the migration flow; returns when this is not a post-rollback start */
static void recovery_check(void)
{
    static uint8_t tbl[FP_TABLE_LEN];
    const esp_partition_t *run = esp_ota_get_running_partition();
    uint32_t running = run ? run->address : 0;
    if (esp_flash_read(NULL, tbl, FP_TABLE_ADDR, FP_TABLE_LEN) != ESP_OK) return;
    uint8_t b = bounce_load(), nb = b;
    enum br_rec_act a = br_rec_decide(fp_table_classify(tbl, FP_TABLE_LEN), running, s_j.state, b, &nb);
    if (a == BR_REC_NONE) return;
    if (a == BR_REC_RETRY_MAIN) {
        msg("rollback detected, trying the main firmware again (%u/%d)", nb, BR_REC_MAX_BOUNCE);
        if (DRY) printf("bridge: DRY RUN: bounce not stored, otadata untouched; entering recovery mode instead\n");
        else {
            bounce_store(nb);
            esp_err_t e = fw_otadata_select(1, FP_OTA_IMG_NEW);
            if (e == ESP_OK) { vTaskDelay(pdMS_TO_TICKS(1000)); esp_restart(); }
            msg("otadata -> app1 failed (%s); recovery mode", esp_err_to_name(e));
        }
    } else msg("main firmware failed to start twice; recovery mode");
    /* RECOVERY: network from the storage blobs, page with reinstall / try again; never returns */
    g_br.recovery = true;
    g_br.legacy_ok = false;
    skip_import();   /* network/hw blobs from storage; overwrites g_br.msg */
    msg("%s", a == BR_REC_STAY ? "main firmware failed to start twice; recovery mode" : "recovery mode (retry could not be started)");
    bool ovr;
    get_manifest_url(g_br.manifest_url, sizeof g_br.manifest_url, &ovr);
    net_start(s_net, s_hw);
    web_start();
    while (!net_wait_ip(10000)) printf("bridge: recovery: waiting for network\n");
    for (;;) {
        int r = g_br.req;
        if (r == BR_REQ_RETRY) { g_br.busy = true; boot_main(BR_REQ_RETRY); }
        else if (r == BR_REQ_REINSTALL) { g_br.busy = true; reinstall(); }
        g_br.busy = false;
        g_br.req = BR_REQ_NONE;
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

/* app1 bridge: copy itself to app0 (journal SELFCOPYING -> SELFCOPIED), otadata -> app0, restart. Returns only on failure. */
static esp_err_t self_copy(const struct fp_plan *p, uint32_t size)
{
    esp_err_t e = ESP_OK;
    bool eq = false;
    if (s_j.state != FP_ST_SELFCOPIED || fw_selfcopy_check(p, &eq) != ESP_OK || !eq) {
        journal(FP_ST_SELFCOPYING, size, 0);
        s_sm.legacy_ok = g_br.legacy_ok = false;
        msg("copying the bridge to app0 (%lu B) - do not power off", (unsigned long)p->bridge_extent);
        if ((e = fw_selfcopy_to_app0(p)) != ESP_OK) return e;
        journal(FP_ST_SELFCOPIED, size, 0);
    }
    if ((e = fw_otadata_select(0, FP_OTA_IMG_VALID)) != ESP_OK) return e;
    msg("bridge copied to app0, restarting from there");
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
    return ESP_FAIL;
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
    int jidx;
    if (fw_journal_read(&s_j, &jidx) != ESP_OK) s_j.state = FP_ST_NONE;
    recovery_check();   /* post-rollback (target table, running app0): retry main fw / recovery mode; returns otherwise */

    /* BOOT: precheck (table A, 4 MB, running slot) and point otadata at the bridge so a power loss reboots it */
    err = fw_precheck(&s_slot, &s_bsize);
    /* past the point of no return (self-copy started or staging started)? then legacy is gone: resume without countdown */
    bool past = !DRY && err == ESP_OK && s_j.state >= FP_ST_SELFCOPYING && s_j.state < FP_ST_SAFE_SET;
    if (past && s_j.running_slot == FP_LEG_APP1) {
        struct fp_plan sp;
        struct fp_observed o = {.table = FP_TABLE_LEGACY_A, .running_slot = s_slot};
        int from = FP_E_STATE;
        if (fp_make_plan(FP_LEG_APP1, s_j.reserved[0], s_j.image_size ? s_j.image_size : 0x100, &sp) == FP_OK) {
            bool eq = false;
            o.selfcopy_ok = s_slot == FP_LEG_APP1 && fw_selfcopy_check(&sp, &eq) == ESP_OK && eq;
            from = fp_resume((enum fp_state)s_j.state, &sp, &o);
        }
        printf("bridge: journal %lu (self-copy plan), running 0x%lx -> resume from %d\n", (unsigned long)s_j.state, (unsigned long)s_slot, from);
        if (from < 0) { past = false; msg("journal/slot mismatch (%d): starting over", from); }
        else if (s_slot == FP_LEG_APP1) {       /* interrupted copy or otadata switch: redo now, no countdown */
            s_sm.legacy_ok = g_br.legacy_ok = false;
            err = self_copy(&sp, s_j.image_size);
            msg("self-copy redo failed: %s", esp_err_to_name(err));
            s_sm.st = BR_FAILED; terminal();
        } else s_bsize = s_j.reserved[0];      /* app0 copy: keep the journal's bridge size and original slot */
    }
    if (past) {
        s_sm.resumed = 1;
        s_sm.legacy_ok = g_br.legacy_ok = false;
        if (s_j.running_slot == FP_LEG_APP1) s_slot = FP_LEG_APP1;   /* plan = self-copy plan (staging from app0) */
        printf("bridge: resuming after the point of no return (journal %lu): no countdown\n", (unsigned long)s_j.state);
    }
    if (err == ESP_OK) err = fw_otadata_select(past ? 0 : slot_idx(s_slot), FP_OTA_IMG_VALID);
    if (err == ESP_OK && !DRY && !past) journal(FP_ST_PRECHECKED, 0, 0);
    if (err != ESP_OK) {
        s_slot = esp_ota_get_running_partition()->address;
        s_sm.legacy_ok = g_br.legacy_ok = !past;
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
            snprintf(g_br.plan, sizeof g_br.plan, "bridge 0x%lx (%lu B)%s, image %lu B -> 0x%x, staged %lu B via scratch, legacy %s",
                     (unsigned long)s_slot, (unsigned long)s_bsize, plan.self_copy ? " -> self-copy to app0 first" : "",
                     (unsigned long)m.app_size, FP_DEST, (unsigned long)(plan.n_staged ? plan.staged[0].len : 0),
                     plan.self_copy ? "app0 overwritten by the self-copy" : "app1 overwritten by staging");
            printf("bridge: plan: %s\n", g_br.plan);
            if (fetch_probe_app(app_url, ovr, &m, e, sizeof e) != ESP_OK) msg("app: %s", e);
            else { ok = true; msg("image %s found (%lu B), plan ok; nothing written yet", m.version, (unsigned long)m.app_size); }
        }
        g_br.st = br_sm_step(&s_sm, ok ? BR_EV_OK : BR_EV_FAIL);
        if (s_sm.st == BR_CHECK) vTaskDelay(pdMS_TO_TICKS(30000));
    }
    if (br_sm_terminal(s_sm.st)) terminal();

    /* COUNTDOWN with the big warning: the last moment to cancel (legacy firmware is still fully intact) */
    warn_uart();
    for (int s = COUNTDOWN_S; s > 0 && !g_br.cancel && s_sm.st == BR_COUNTDOWN; s--) {
        g_br.countdown = s;
        if (s % 5 == 0 || s <= 5) printf("bridge: POINT OF NO RETURN in %d s - cancel now to keep the old firmware  (%s)\n", s, BR_WARN_EN);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    if (s_sm.st == BR_COUNTDOWN) {
        s_sm.self_copy = plan.self_copy;
        g_br.countdown = -1;
        g_br.st = br_sm_step(&s_sm, g_br.cancel ? BR_EV_CANCEL : BR_EV_OK);
        if (br_sm_terminal(s_sm.st)) terminal();
    }

    /* SELFCOPY (bridge in legacy app1): copy to app0, otadata -> app0, restart; the copy resumes with journal SELFCOPIED */
    if (s_sm.st == BR_SELFCOPY) {
        err = self_copy(&plan, m.app_size);
        msg("self-copy failed (%s): legacy app0 is gone, reset to retry", esp_err_to_name(err));
        g_br.st = br_sm_step(&s_sm, BR_EV_FAIL);
        terminal();
    }

    /* STAGE: POINT OF NO RETURN (cancel is ignored from here). Real mode with the bridge in app0 overwrites legacy app1. */
    msg("POINT OF NO RETURN: do not power off");
    if (!DRY) write_marker();   /* blobs are written+verified; marker only at the point of no return (a cancelled run re-imports) */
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
        uint8_t *t, *b; size_t bl_len = 0;
        bool ok = payload_load(&t, &b, &bl_len);
        printf("bridge: DRY RUN: would finish (plan above; table %u B, bootloader %u B embedded%s)\n",
               ok ? FP_TABLE_LEN : 0u, (unsigned)bl_len, ok ? "" : ", PAYLOAD UNAVAILABLE");
        free(t); free(b);
    }
    if (s_sm.st != BR_FINISH) terminal();

    /* FINISH: safe otadata target, then the IRAM finisher (does not return on success) */
    warn_uart();
    erase_legacy();   /* image staged+verified, blobs+marker written: erase legacy settings right before the finisher */
    err = plan.fallback_slot ? fw_otadata_select(0, FP_OTA_IMG_VALID) : ESP_OK;   /* legacy app0 while the bridge is overwritten */
    if (err == ESP_OK) {
        journal(FP_ST_SAFE_SET, m.app_size, crc);
        uint8_t *t, *b; size_t bl_len;
        err = payload_load(&t, &b, &bl_len) ? fw_finish(&plan, FP_ST_SAFE_SET, crc, t, b, bl_len) : ESP_ERR_NO_MEM;
        free(t); free(b);
    }
    msg("finisher failed (%s), rolled back", esp_err_to_name(err));
    g_br.st = br_sm_step(&s_sm, BR_EV_FAIL);
    terminal();
}
