// Migration bridge: decide from the flash (bridge_core.c) -> import settings -> network -> manifest + size checks (no writes) ->
// warning + countdown (cancel ok) -> POINT OF NO RETURN -> [copy to app0] -> loader + certs -> finisher -> the loader installs the app.
// CONFIG_BRIDGE_DRY_RUN: no flash write except otadata/NVS "storage"; after the countdown it boots back to the legacy slot.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_flash.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "../../../main/xzg_cores.h"
#include "esp_app_desc.h"
#include "payload.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "legacy_import.h"
#include "legacy_lfs.h"
#include "bridge_core.h"
#include "flash_writer.h"
#include "fetch.h"
#include "net.h"
#include "bridge.h"
#include "loader_logic.h"
#include "freertos/semphr.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "psa/crypto.h"
#include "soc/gpio_reg.h"

#ifdef CONFIG_BRIDGE_DRY_RUN
#define DRY 1
#else
#define DRY 0
#endif
#define COUNTDOWN_S CONFIG_BRIDGE_COUNTDOWN_S
#define NVS_MIN_FREE 100   /* entries of 32 bytes; loader command, marker and counters need about 50 */

#define MANIFEST_DEF XZG_RELEASE_BASE "/latest/download/manifest.json"

/* new bootloader + partition table for this flash size (embedded, see payload.c); false on OOM / corrupt payload */
static bool payload_load(const xzg_layout_t *lay, uint8_t **tbl, uint8_t **bl, size_t *bl_len)
{
    size_t tl = 0;
    const xzg_layout_t *l = NULL;
    *tbl = payload_table(lay->flash_mb, &tl);
    *bl = payload_bootloader(lay->flash_mb, !fw_dual_core(), bl_len);
    if (*tbl && *bl && tl == FP_TABLE_LEN && fw_table_check(*tbl, &l, NULL) == FP_TABLE_TARGET && l->flash_mb == lay->flash_mb &&
        fw_bootloader_check(*bl, *bl_len, lay->flash_mb) == ESP_OK) return true;
    free(*tbl); free(*bl); *tbl = *bl = NULL;
    return false;
}

XZG_CORES_RECORD(CONFIG_FREERTOS_NUMBER_OF_CORES);

struct br_status g_br = {.countdown = -1, .legacy_ok = true, .facts = {.diff = -1, .nvs = -1}};
static struct br_sm s_sm;
static struct br_core s_c;
static cJSON *s_net, *s_hw;

static void msg(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void msg(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_br.msg, sizeof g_br.msg, fmt, ap);
    va_end(ap);
    g_br.err = false;
    printf("bridge: %s\n", g_br.msg);
    char l[sizeof g_br.msg + 16];
    size_t n = snprintf(l, sizeof l, "%lu s: %s\n", (unsigned long)(esp_log_timestamp() / 1000), g_br.msg), o = strlen(g_br.log);
    while (o + n >= sizeof g_br.log) {   /* drop the oldest line; the page may read a line twice, never beyond the end */
        char *e = strchr(g_br.log, '\n');
        size_t k = e ? (size_t)(e + 1 - g_br.log) : o;
        memmove(g_br.log, g_br.log + k, o - k + 1);
        o -= k;
    }
    memcpy(g_br.log + o, l, n + 1);
}

static char s_err[160];
static void msg_err(void)   /* the step is repeated; the page keeps the error */
{
    msg("%s", s_err);
    strlcpy(g_br.last_err, s_err, sizeof g_br.last_err);
    g_br.err = true;
}

/* ---- deadline: nobody may be near the board. Before the point of no return the old firmware is started again when the
   bridge gets nowhere (no network, no release, something hangs); behind it the bridge starts itself again and continues. */
#define DL_BEFORE_S 900
#define DL_AFTER_S  1800
static volatile int s_dl;             /* seconds left, 0 = off */
static volatile bool s_dl_past;
static SemaphoreHandle_t s_dl_mx;     /* taken for ever once the deadline has struck: the main task cannot commit any more */

static bool boot_old(void)            /* the other slot of the old table; IDF verifies the image before it selects it */
{
    const esp_partition_t *p = esp_ota_get_next_update_partition(NULL);
    esp_err_t e = p && p != esp_ota_get_running_partition() ? esp_ota_set_boot_partition(p) : ESP_ERR_NOT_FOUND;
    printf("bridge: selecting the old firmware: 0x%x\n", e);
    return e == ESP_OK;
}

static void dl_task(void *a)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        xSemaphoreTake(s_dl_mx, portMAX_DELAY);
        if (s_dl && !--s_dl) {
            printf("bridge: deadline, %s\n", s_dl_past ? "starting again" : "back to the old firmware");
            if (!s_dl_past) boot_old();
            esp_restart();
        }
        xSemaphoreGive(s_dl_mx);
    }
}

static void deadline(int secs, bool past)
{
    if (!s_dl_mx) {
        s_dl_mx = xSemaphoreCreateMutex();
        xTaskCreate(dl_task, "deadline", 6144, NULL, 10, NULL);
    }
    xSemaphoreTake(s_dl_mx, portMAX_DELAY);
    s_dl = secs; s_dl_past = past;
    xSemaphoreGive(s_dl_mx);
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

/* the settings are in "storage" already: restarted after the point of no return, or the old firmware is an IDF one */
static void load_storage(void)
{
    nvs_handle_t h;
    if (nvs_open("storage", NVS_READONLY, &h) == ESP_OK) {
        s_net = load_blob(h, LEGACY_NS_NETWORK);
        s_hw = load_blob(h, LEGACY_NS_HW);
        nvs_close(h);
    }
    msg("settings: network %s, board %s", s_net ? "found" : "not set (defaults)", s_hw ? "found" : "NOT FOUND (no Ethernet)");
}

int br_core_legacy_settings(void) { return legacy_settings_present(); }

int br_core_erase_legacy(void)
{
    int n = legacy_erase_legacy_namespaces();   /* idempotent */
    printf("bridge: ERASE_LEGACY %s\n", n ? "failed" : "ok");
    return n;
}

static bool read_legacy(struct legacy_import_result *r)   /* writes nothing */
{
    if (legacy_import_to_json(legacy_nvs_ops(), r) != 0) return false;
    if (!r->hw) {   /* 20240914 and older: board only in LittleFS /configHw.json (read-only mount) */
        static char hwtxt[1024];
        if (legacy_lfs_read_hw(hwtxt, sizeof hwtxt) > 0) r->hw = legacy_hw_from_json(hwtxt, legacy_nvs_ops());
    }
    return true;
}

static void sha256(const uint8_t *d, size_t n, uint8_t out[32])
{
    size_t l = 0;
    psa_crypto_init();
    if (psa_hash_compute(PSA_ALG_SHA_256, d, n, out, 32, &l) != PSA_SUCCESS) memset(out, 0, 32);   /* no password fits */
}

static bool do_import(void)
{
    struct legacy_import_result r;
    if (!read_legacy(&r)) { msg("legacy import failed"); return false; }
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
    char salt[17];
    snprintf(salt, sizeof salt, "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
    bool login = cJSON_IsTrue(cJSON_GetObjectItem(r.network, "webAuth"));
    cJSON *acc = legacy_access(r.network, salt, sha256);
    bad |= put_blob(h, "accessCfg", acc, &g_br.imported);
    bad |= put_blob(h, LEGACY_NS_NETWORK, r.network, &g_br.imported);
    bad |= put_blob(h, LEGACY_NS_SYSTEM, r.system, &g_br.imported);
    bad |= put_blob(h, LEGACY_NS_MQTT, r.mqtt, &g_br.imported);
    bad |= put_blob(h, LEGACY_NS_VPN, r.vpn, &g_br.imported);
    bad |= put_blob(h, LEGACY_NS_HW, r.hw, &g_br.imported);
    bad |= put_blob(h, "hw-cand", cand, &g_br.imported);
    cJSON_Delete(cand);
    nvs_close(h);
    if (login && !acc) msg("the web login of the old firmware cannot be carried over: set a new one afterwards");
    cJSON_Delete(acc);
    msg("imported %d of %d legacy keys%s", r.keys_found, r.keys_total, bad ? ", WRITE FAILED" : "");
    if (!s_net && !s_hw) {              /* kept for the network bring-up; single core: it is up already */
        s_net = r.network; s_hw = r.hw;
        r.network = r.hw = NULL;
    }
    legacy_import_free(&r);
    return !bad;
}

static void get_manifest_url(char *out, size_t n, bool *override)
{
    nvs_handle_t h;
    size_t l = n;
    *override = false;
    if (BR_TEST_BUILD && nvs_open("bridge", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_str(h, "manifest_url", out, &l) == ESP_OK && out[0]) *override = true;
        nvs_close(h);
    }
    if (!*override) strlcpy(out, MANIFEST_DEF, n);
}

static void warn_uart(void)
{
    printf("\n!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n"
           "!! %s\n!! %s\n"
           "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n\n", BR_WARN_EN, BR_WARN_RU);
}

static struct br_release s_r;
static char s_app_url[LDR_URL_MAX + 1], s_fs_url[LDR_URL_MAX + 1];

static bool file_url(const struct br_file *f, char *out, size_t n, char *err, int errlen)
{
    if (ldr_file_url(g_br.manifest_url, s_r.tag, f->file, out, n) == 0) return true;
    snprintf(err, errlen, "URL of %s is too long", f->file);
    return false;
}

/* manifest -> sizes and plan -> all four files are on the server. No flash writes: failure or cancel leaves legacy untouched */
static bool check_release(void)
{
    bool ovr;
    get_manifest_url(g_br.manifest_url, sizeof g_br.manifest_url, &ovr);
    if (!BR_TEST_BUILD && !net_wait_time(30000)) {
        snprintf(s_err, sizeof s_err, "no time from the NTP server: https certificates cannot be checked");
        return false;
    }
    msg("reading %s%s", g_br.manifest_url, ovr ? " (runtime override)" : "");
    if (fetch_manifest(g_br.manifest_url, BR_TEST_BUILD, s_c.lay, &s_r, s_err, sizeof s_err) != ESP_OK) return false;
    int pe = br_core_plan(&s_c, &s_r);
    if (pe != FP_OK) {
        snprintf(s_err, sizeof s_err, "no plan (%d): bridge %lu B at 0x%lx, loader %lu B", pe, (unsigned long)s_c.bridge_size,
                 (unsigned long)s_c.slot, (unsigned long)s_r.loader.size);
        return false;
    }
    strlcpy(g_br.version, s_r.version, sizeof g_br.version);
    snprintf(g_br.plan, sizeof g_br.plan, "%s; flash %lu MB, layout %u MB; bridge at 0x%lx (%lu B)%s; loader %lu B -> 0x%lx",
             s_c.src ? s_c.src->name : "new table", (unsigned long)(s_c.phys >> 20), s_c.lay->flash_mb, (unsigned long)s_c.slot, (unsigned long)s_c.bridge_size,
             s_c.plan.self_copy ? ", is copied to app0 first" : "", (unsigned long)s_r.loader.size, (unsigned long)s_c.lay->loader_off);
    printf("bridge: plan: %s\n", g_br.plan);
    g_br.facts.src = s_c.src ? s_c.src->name : NULL;
    g_br.facts.slot = s_c.slot; g_br.facts.size = s_c.bridge_size; g_br.facts.loader = s_r.loader.size;
    g_br.facts.flash_mb = s_c.phys >> 20; g_br.facts.copy = s_c.plan.self_copy; g_br.facts.files = false;
    g_br.facts.layout_mb = s_c.lay->flash_mb;
    uint8_t *t, *b; size_t bl;
    if (!payload_load(s_c.lay, &t, &b, &bl)) { snprintf(s_err, sizeof s_err, "embedded bootloader or table unusable"); return false; }
    uint32_t crc;
    int diff = fw_boot_diff(b, bl, &crc);
    free(t); free(b);
    nvs_stats_t ns = {0};
    nvs_get_stats(NULL, &ns);
    g_br.facts.diff = diff; g_br.facts.nvs = ns.available_entries;
    msg("last step: %d bootloader sectors differ (old CRC32 %08lx); NVS: %u entries free", diff, (unsigned long)crc, (unsigned)ns.available_entries);
    if (s_c.src && s_c.src->idf && s_c.next == FP_DO_FRESH) {   /* behind the point of no return nobody could do anything about it */
        if (diff < 0 || diff > FW_BOOT_DIFF_MAX) { snprintf(s_err, sizeof s_err, "refused: unknown bootloader, %d sectors differ", diff); return false; }
        if (ns.available_entries < NVS_MIN_FREE) { snprintf(s_err, sizeof s_err, "refused: settings storage (NVS) is nearly full"); return false; }
    }
    if (!file_url(&s_r.app, s_app_url, sizeof s_app_url, s_err, sizeof s_err) || !file_url(&s_r.fs, s_fs_url, sizeof s_fs_url, s_err, sizeof s_err)) return false;
    const struct br_file *f[] = {&s_r.loader, &s_r.certs, &s_r.app, &s_r.fs};
    for (int i = 0; i < 4; i++) {
        char u[LDR_URL_MAX + 1];
        if (!file_url(f[i], u, sizeof u, s_err, sizeof s_err) || fetch_probe(u, BR_TEST_BUILD, f[i], s_err, sizeof s_err) != ESP_OK) return false;
    }
    g_br.facts.files = true;
    msg("release %s found, all files are there", s_r.version);
    return true;
}

static esp_err_t get_file(void *ctx, const struct br_file *f, const char *project, uint32_t addr, char *err, int errlen)
{
    char u[LDR_URL_MAX + 1];
    if (!file_url(f, u, sizeof u, err, errlen)) return ESP_ERR_INVALID_SIZE;
    msg("downloading %s (%lu B)%s", f->file, (unsigned long)f->size, addr ? "" : " [dry run: verify only]");
    return fetch_file(u, BR_TEST_BUILD, f, project, addr, err, errlen);
}

static bool stage(void)
{
    if (!DRY) return br_core_stage(&s_c, &s_r, s_app_url, s_fs_url, get_file, NULL, s_err, sizeof s_err) == ESP_OK;
    return get_file(NULL, &s_r.loader, BR_PROJECT_LDR, 0, s_err, sizeof s_err) == ESP_OK &&
           get_file(NULL, &s_r.certs, NULL, 0, s_err, sizeof s_err) == ESP_OK &&
           get_file(NULL, &s_r.app, BR_PROJECT_DEF, 0, s_err, sizeof s_err) == ESP_OK;
}

static void legacy_gone(void) { s_sm.legacy_ok = g_br.legacy_ok = false; }

static void net_up(void)
{
    static bool up;
    if (up) return;
    up = true;
    if (!s_net && !s_hw) load_storage();
    net_start(s_net, s_hw);
    web_start();
}

/* page with a "try again" button; true = pressed, false = `secs` are over (0 = wait for ever) */
static bool wait_retry(int secs)
{
    net_up();
    net_radio(true);
    g_br.retry = false;
    g_br.can_retry = true;
    for (int s = 0; !g_br.retry && (!secs || s < secs); s++) vTaskDelay(pdMS_TO_TICKS(1000));
    g_br.can_retry = false;
    return g_br.retry;
}

static void terminal(void)
{
    g_br.st = s_sm.st;
    g_br.countdown = -1;
    deadline(0, false);
    if (br_sm_action(&s_sm) == BR_ACT_BOOT_LEGACY && boot_old()) { vTaskDelay(pdMS_TO_TICKS(3000)); esp_restart(); }
    printf("bridge: %s; waiting on the status page\n", br_sm_name(s_sm.st));
    wait_retry(0);
    esp_restart();
}

static void step(enum br_ev ev)
{
    g_br.at = s_sm.st;
    g_br.st = br_sm_step(&s_sm, ev);
    if (br_sm_terminal(s_sm.st)) terminal();
}

/* A dual-core build stops at the start on an ESP32-SOLO-1 (release 20240914 is a single-core build, so such boards get here). The old
   firmware stays untouched, nothing is written, not even the imported settings, until a release with a single-core build was found.
   Returns when it was; else the page says why and the old firmware starts again. */
#define SOLO_WAIT_S 300
static void solo_gate(void)
{
    struct legacy_import_result r;
    deadline(DL_BEFORE_S, false);
    if (br_core_legacy_settings() && read_legacy(&r)) {
        s_net = r.network; s_hw = r.hw;
        r.network = r.hw = NULL;
        legacy_import_free(&r);
    }
    msg("this ESP32 has only one CPU core (SOLO-1): looking for a release with firmware for it");
    net_up();
    int64_t end = esp_timer_get_time() + SOLO_WAIT_S * 1000000LL;
    snprintf(s_err, sizeof s_err, "no network");
    while (!g_br.cancel && esp_timer_get_time() < end) {
        if (net_wait_ip(5000)) {
            if (check_release()) return;
            msg_err();
            if (strstr(s_err, BR_E_NO_SOLO)) break;
        }
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
    g_br.solo = true;
    msg("this ESP32 has only one CPU core (SOLO-1), no firmware for it was found (%.60s): refused, nothing changed, the old firmware starts again", s_err);
    g_br.err = true;
    for (int s = 0; s < SOLO_WAIT_S && !g_br.cancel; s++) vTaskDelay(pdMS_TO_TICKS(1000));
    step(BR_EV_CANCEL);
}

/* does not return on success */
static void finish(void)
{
    uint8_t *t, *b; size_t bl_len;
    s_sm.st = g_br.st = BR_FINISH;
    deadline(0, true);               /* nothing may restart the chip from here on */
    warn_uart();
    net_radio(false);                /* no current peaks while bootloader and table are written */
    vTaskDelay(pdMS_TO_TICKS(300));
    for (int n = 1;; n++) {
        enum fw_fin f = FW_FIN_REFUSED;
        if (payload_load(s_c.lay, &t, &b, &bl_len)) {
            f = br_core_finish(&s_c, t, b, bl_len);
            free(t); free(b);
        }
        if (f == FW_FIN_OTADATA && n < 3) { br_core_start(&s_c); continue; }
        if (f == FW_FIN_BROKEN) msg("bootloader or partition table could not be written: DO NOT POWER OFF, the board needs a USB flash afterwards");
        else if (f == FW_FIN_RESTORED) msg("bootloader or partition table could not be written; the old content is back, nothing is lost");
        else if (f == FW_FIN_OTADATA) msg("the loader could not be selected (otadata)");
        else msg("the last step was refused: something is not complete");
        break;
    }
    step(BR_EV_FAIL);
}

static void self_copy(void)
{
    legacy_gone();
    s_sm.st = g_br.st = g_br.at = BR_SELFCOPY;
    msg("copying the bridge to app0 (%lu B) - do not power off", (unsigned long)s_c.bridge_size);
    esp_err_t e = br_core_selfcopy(&s_c);
    if (e == ESP_OK) {
        msg("bridge copied to app0, restarting from there");
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    }
    msg("copy to app0 failed (0x%x)", e);
    s_sm.st = BR_FAILED;
    terminal();
}

void app_main(void)
{
    g_br.dry = DRY;
    br_sm_init(&s_sm, DRY);
    printf("bridge: XZG migration bridge %s%s\n", esp_app_get_description()->version, DRY ? " (DRY RUN)" : "");
    esp_err_t err = nvs_flash_init();   /* never erase: the NVS partition holds the settings */
    if (err != ESP_OK) {
        if (br_core_past_blind()) {
            legacy_gone();
            br_core_loader_blind();
        }
        msg("settings storage (NVS) unusable: 0x%x", err);
        step(BR_EV_FAIL);
    }

    msg("bridge %s%s, reset reason %d, strapping 0x%lx", esp_app_get_description()->version, DRY ? " (dry run)" : "", (int)esp_reset_reason(),
        (unsigned long)REG_READ(GPIO_STRAP_REG));
    for (int i = 0; i < 2; i++) {   /* as the old firmware left it: seq and state (0 new, 1 pending, 2 valid, ffffffff undefined) */
        uint32_t e[8] = {0};
        esp_flash_read(NULL, e, FP_OTADATA_ADDR + i * FP_SECTOR, sizeof e);
        printf("bridge: otadata %d: seq %lx state %lx\n", i, (unsigned long)e[0], (unsigned long)e[6]);
    }
    for (int n = 0; (err = br_core_start(&s_c)) != ESP_OK && n < 3; n++) vTaskDelay(pdMS_TO_TICKS(500));
    if (err != ESP_OK && br_core_past_blind()) {
        legacy_gone();
        msg("flash cannot be read (0x%x)", err);
        step(BR_EV_FAIL);
    }
    printf("bridge: table %d, slot 0x%lx, journal %lu, flash %lu KB, layout %u MB -> %d\n", s_c.table, (unsigned long)s_c.slot,
           (unsigned long)s_c.j.state, (unsigned long)(s_c.phys >> 10), s_c.lay ? s_c.lay->flash_mb : 0, s_c.next);
    if (err == ESP_OK && s_c.single_core && s_c.next == FP_DO_FRESH) solo_gate();
    if (s_c.refused) printf("bridge: the bootloader did not start the loader %d times\n", BR_FIN_MAX);
    bool past = err == ESP_OK && (s_c.next == FP_DO_SELFCOPY || s_c.next == FP_DO_STAGE || s_c.next == FP_DO_FINISH);
    if (past) {
        if (DRY) { msg("dry run: an unfinished migration is not continued"); legacy_gone(); step(BR_EV_FAIL); }
        printf("bridge: resuming after the point of no return: no countdown\n");
        s_sm.resumed = 1;
        legacy_gone();
        deadline(DL_AFTER_S, true);
        if (s_c.next == FP_DO_SELFCOPY) self_copy();
        if (s_c.next == FP_DO_FINISH) finish();
    } else {
        if (err == ESP_OK && s_c.next == FP_DO_REFUSE) err = ESP_ERR_NOT_SUPPORTED;
        if (err == ESP_OK) err = DRY ? ESP_OK : br_core_prechecked(&s_c);
        if (err == ESP_OK) deadline(DL_BEFORE_S, false);
        else msg("this board cannot be migrated (0x%x): nothing changed", err);
    }
    step(err == ESP_OK ? BR_EV_OK : BR_EV_FAIL);

    /* IMPORT */
    bool have = past || (s_c.src && s_c.src->idf);
    if (have && !s_net && !s_hw) load_storage();
    step(have || do_import() ? BR_EV_OK : BR_EV_FAIL);

    /* NET (+ status page) */
    net_up();
    while (!net_wait_ip(10000)) step(g_br.cancel ? BR_EV_CANCEL : BR_EV_FAIL);
    { char d[48]; net_describe(d, sizeof d); msg("network: %s, PHY %s", d, net_phy()); }
    step(BR_EV_OK);

    /* CHECK */
    while (s_sm.st == BR_CHECK) {
        if (g_br.cancel) step(BR_EV_CANCEL);
        bool ok = check_release();
        if (!ok) msg_err();
        else if (s_c.refused) {
            /* the same loader again only on request; another one (new release) by itself */
            if (br_core_loader_is(&s_c, &s_r.loader)) {
                msg("the bootloader does not start the loader of release %s. Try again, or wait for a newer release", s_r.version);
                if (!wait_retry(600)) continue;
            }
            if ((err = br_core_retry(&s_c)) != ESP_OK) { snprintf(s_err, sizeof s_err, "flash or NVS write failed (0x%x)", err); msg_err(); ok = false; }
        }
        step(ok ? BR_EV_OK : BR_EV_FAIL);
        if (!ok) vTaskDelay(pdMS_TO_TICKS(30000));
    }

    /* COUNTDOWN: the last moment to cancel */
    if (s_sm.st == BR_COUNTDOWN) {
        warn_uart();
        for (int s = COUNTDOWN_S; s > 0 && !g_br.cancel; s--) {
            g_br.countdown = s;
            if (s % 5 == 0 || s <= 5) printf("bridge: POINT OF NO RETURN in %d s - cancel now to keep the old firmware\n", s);
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
        g_br.countdown = -1;
        if (g_br.cancel) step(BR_EV_CANCEL);
        s_sm.self_copy = s_c.plan.self_copy;
        deadline(DRY ? DL_BEFORE_S : DL_AFTER_S, !DRY);   /* does not return if the old firmware was selected just now */
        if (!DRY && (err = br_core_commit(&s_c)) != ESP_OK) { msg("otadata or NVS write failed (0x%x): nothing changed", err); step(BR_EV_FAIL); }
        step(BR_EV_OK);
        printf("bridge: POINT OF NO RETURN passed%s\n", DRY ? " (dry run)" : "");
    }
    if (s_sm.st == BR_SELFCOPY) self_copy();
    if (!DRY) legacy_gone();

    /* STAGE: from here on it tries until it works, with a fresh manifest each time */
    for (int n = 0; s_sm.st == BR_STAGE; n++) {
        bool ok = (!n || check_release()) && stage();
        if (!ok) msg_err();
        step(ok ? BR_EV_OK : BR_EV_FAIL);
        if (!ok) vTaskDelay(pdMS_TO_TICKS(n < 5 ? 10000 : 60000));
    }
    msg("loader installed and verified, last step");
    finish();
}
