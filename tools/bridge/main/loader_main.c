// LOADER profile entry: factory partition. Reads the NVS "ldr" command (main/ldr_proto.h), decides (loader_logic.h),
// installs from the network or serves the page (loader_web.c), starts app0.
#include "loader.h"
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_chip_info.h"
#include "esp_attr.h"
#include "esp_app_desc.h"
#include "sdkconfig.h"
#include "cJSON.h"
#include "net.h"
#include "http_open.h"
#include "../../../main/ghmirror.h"
#include "certs.h"
#include "loader_logic.h"
#include "loader_manifest.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define RTC_MAGIC 0x4C445232u
#define MANIFEST_MAX 16384
#define NO_NET ESP_ERR_INVALID_STATE

struct ldr_status g_ldr;
RTC_NOINIT_ATTR static uint32_t s_rtc_magic, s_crashes, s_crashes_inv;
static nvs_handle_t s_nvs;

struct img { char url[LDR_URL_MAX + 1]; uint32_t size; uint8_t sha[32]; bool has_sha; };
static struct img s_cmd, s_cmdfs, s_last;

void ldr_msg(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_ldr.msg, sizeof g_ldr.msg, fmt, ap);
    va_end(ap);
    printf("loader: %s\n", g_ldr.msg);
}

/* panics of the loader itself in a row; the app's crashes arrive as otadata state ABORTED or as LDR_OP_RECOVER */
static void crash_count(uint32_t n) { s_rtc_magic = RTC_MAGIC; s_crashes = n; s_crashes_inv = ~n; }
static bool reset_was_crash(void)
{
    esp_reset_reason_t r = esp_reset_reason();
    return r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT;
}

/* ---- NVS ---- */
static uint8_t get_u8(const char *k) { uint8_t v = 0; nvs_get_u8(s_nvs, k, &v); return v; }

static bool get_img(struct img *i, const char *url, const char *size, const char *sha)
{
    size_t l = sizeof i->url, s = sizeof i->sha;
    memset(i, 0, sizeof *i);
    if (nvs_get_str(s_nvs, url, i->url, &l) != ESP_OK) i->url[0] = 0;
    nvs_get_u32(s_nvs, size, &i->size);
    i->has_sha = nvs_get_blob(s_nvs, sha, i->sha, &s) == ESP_OK && s == 32;
    return i->url[0];
}

static void get_good(void)   /* only what the build was: nothing to install from */
{
    size_t l = sizeof g_ldr.gver, s = 32;
    uint8_t sha[32];
    uint32_t size = 0;
    if (nvs_get_blob(s_nvs, LDR_K_GOOD_SHA, sha, &s) != ESP_OK || s != 32 || nvs_get_str(s_nvs, LDR_K_GOOD_VER, g_ldr.gver, &l) != ESP_OK) {
        g_ldr.gver[0] = 0;
        return;
    }
    for (int i = 0; i < 32; i++) sprintf(g_ldr.gsha + 2 * i, "%02x", sha[i]);
    nvs_get_u32(s_nvs, LDR_K_GOOD_SIZE, &size);
    g_ldr.grel = g_ldr.last && !memcmp(s_last.sha, sha, 32);
    g_ldr.gsame = ldr_app_is(size, sha);
}

static void set_state(uint8_t state, esp_err_t e)
{
    nvs_set_u8(s_nvs, LDR_K_STATE, state);
    nvs_set_i32(s_nvs, LDR_K_ERR, e);
    nvs_set_str(s_nvs, LDR_K_MSG, g_ldr.msg);
    nvs_commit(s_nvs);
}
static void end_op(uint8_t state, esp_err_t e)
{
    if (!g_ldr.op) return;   /* no command, nothing to report */
    g_ldr.op = 0;            /* the key stays for the app's report; OK / FAILED ends the command, see decide() */
    nvs_erase_key(s_nvs, LDR_K_FROM);   /* an older app writes commands without it: a stale one would void them */
    set_state(state, e);
}

static void set_cand(const struct img *i)   /* NULL: app0 is no known release */
{
    nvs_erase_key(s_nvs, LDR_K_CAND_URL);
    nvs_erase_key(s_nvs, LDR_K_CAND_SIZE);
    nvs_erase_key(s_nvs, LDR_K_CAND_SHA);
    if (i && i->has_sha) {
        nvs_set_blob(s_nvs, LDR_K_CAND_SHA, i->sha, 32);
        nvs_set_u32(s_nvs, LDR_K_CAND_SIZE, i->size);
        nvs_set_str(s_nvs, LDR_K_CAND_URL, i->url);
    }
    nvs_commit(s_nvs);
}

void ldr_uploaded(bool fs)
{
    if (!fs) {
        nvs_erase_key(s_nvs, LDR_K_ABRT);
        nvs_erase_key(s_nvs, LDR_K_AUTO);
        set_cand(NULL);
    }
    if (g_ldr.op == LDR_OP_APP_UPLOAD && fs) return;   /* still waiting for the app */
    end_op(LDR_ST_OK, ESP_OK);
}

/* ---- start of the app ---- */
/* does not return when the app starts. force: also without its web FS ("start anyway") */
static bool boot_app(bool force)
{
    if (!force && !ldr_fs_ok()) return false;   /* the app has no pages without it */
    if (!ldr_app_ok() || esp_ota_set_boot_partition(ldr_app_part()) != ESP_OK) return false;
    crash_count(0);
    printf("loader: starting the app\n");
    esp_restart();
    return true;
}
static void boot_or_say(void)
{
    if (!boot_app(false)) ldr_msg(g_ldr.fs ? "no bootable app" : "filesystem missing");
}

/* ---- installation from the network ---- */
static int http_rd(void *ctx, uint8_t *b, int max) { return esp_http_client_read(ctx, (char *)b, max); }

static esp_err_t install_url(const struct img *i, bool fs, char *err, int errlen)
{
    int64_t len = 0;
    if (!i->url[0]) { snprintf(err, errlen, "no URL"); return ESP_ERR_NOT_FOUND; }
    if (!net_wait_ip(30000)) { snprintf(err, errlen, "no network"); return NO_NET; }
    while (!ldr_claim()) vTaskDelay(pdMS_TO_TICKS(500));   /* an upload runs */
    if (g_ldr.req) { ldr_release(); snprintf(err, errlen, "stopped"); return ESP_ERR_NOT_FINISHED; }
    esp_err_t e = ESP_FAIL;
    g_ldr.ph = 'd'; g_ldr.failed = false; g_ldr.done = g_ldr.total = 0;
    esp_http_client_handle_t h = http_open(i->url, i->has_sha, &len, err, errlen);   /* plain http only with a SHA-256 */
    if (h) {
        if (i->size && len > 0 && len != i->size) {   /* before the erase */
            snprintf(err, errlen, "file has %ld B, expected %lu", (long)len, (unsigned long)i->size);
            e = ESP_ERR_INVALID_CRC;
        } else {
            uint32_t size = i->size ? i->size : len > 0 ? (uint32_t)len : 0;   /* 0: refused by ldr_install */
            e = ldr_install(fs, http_rd, h, size, i->has_sha ? i->sha : NULL, err, errlen);
        }
        esp_http_client_close(h);
        esp_http_client_cleanup(h);
    }
    if (e != ESP_OK) { g_ldr.ph = 0; g_ldr.failed = true; }
    ldr_release();
    return e;
}

static esp_err_t fetch_release(const char *url, struct ldr_release *r, bool octal, char *err, int errlen)
{
    int64_t len = 0;
    if (!net_wait_ip(30000)) { snprintf(err, errlen, "no network"); return NO_NET; }
    /* a manifest has no hash of its own: plain http only for builds whose release server is http (tests) */
    esp_http_client_handle_t h = http_open(url, !strncmp(XZG_RELEASE_BASE, "http://", 7), &len, err, errlen);
    if (!h) return ESP_FAIL;
    char *b = len < MANIFEST_MAX ? malloc(MANIFEST_MAX) : NULL;
    int n = 0, k;
    while (b && n < MANIFEST_MAX - 1 && (k = esp_http_client_read(h, b + n, MANIFEST_MAX - 1 - n)) > 0) n += k;
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    const char *w = "manifest: too large";
    if (b && n < MANIFEST_MAX - 1) {
        char v[sizeof g_ldr.variant + 8];
        b[n] = 0;
        snprintf(v, sizeof v, "%s-octal", g_ldr.variant);
        w = octal ? ldr_manifest_parse(b, v, r) : "";
        if (w) w = ldr_manifest_parse(b, g_ldr.variant, r);
    }
    free(b);
    if (w) snprintf(err, errlen, "%s", w);
    return w ? ESP_FAIL : ESP_OK;
}

/* app and web FS of the release next to `ref` (what is there now), or of the latest release if ref is NULL */
static esp_err_t install_release(const char *ref, bool app, char *err, int errlen)
{
    static struct ldr_release r;
    static struct img i;
    char url[LDR_URL_MAX + 1];
    if (!ref || ldr_manifest_url(ref, url, sizeof url)) strlcpy(url, XZG_RELEASE_BASE "/latest/download/manifest.json", sizeof url);
    esp_err_t e = fetch_release(url, &r, strstr(s_cmd.url, "octal") || strstr(s_last.url, "octal"), err, errlen);
    for (int fs = 1; e == ESP_OK && fs >= (app ? 0 : 1); fs--) {   /* the web FS first: with the app in, only a start is left */
        const struct ldr_file *f = fs ? &r.fs : &r.app;
        i.size = f->size; i.has_sha = true;
        memcpy(i.sha, f->sha, 32);
        if (ldr_file_url(url, r.tag, f->file, i.url, sizeof i.url)) { snprintf(err, errlen, "URL too long"); return ESP_FAIL; }
        ldr_msg("release %s: %s", r.tag, fs ? "web files" : "firmware");
        e = install_url(&i, fs, err, errlen);
        if (e == ESP_OK && !fs) set_cand(&i);
    }
    if (e == ESP_OK) ldr_msg("release %s installed", r.tag);
    return e;
}

static esp_err_t install_cmd(char *err, int errlen)
{
    uint8_t want = ldr_parts(g_ldr.op), done = get_u8(LDR_K_DONE);
    esp_err_t e = ESP_OK;
    for (int fs = 0; e == ESP_OK && fs < 2; fs++) {
        uint8_t bit = fs ? LDR_DONE_FS : LDR_DONE_APP;
        if (!(want & bit) || (done & bit)) continue;
        const struct img *i = fs && want != LDR_DONE_FS ? &s_cmdfs : &s_cmd;
        if (want == (LDR_DONE_APP | LDR_DONE_FS)) ldr_msg("%s (%d/2)", fs ? "web files" : "firmware", fs + 1);   /* op 6: which bar is this */
        if ((e = install_url(i, fs, err, errlen)) != ESP_OK) break;
        if (!fs) set_cand(i);
        nvs_set_u8(s_nvs, LDR_K_DONE, done |= bit);
        nvs_commit(s_nvs);
    }
    if (e == ESP_OK) ldr_msg("installed");
    return e;
}

/* Tries until something is installed and the app starts, or the user asks for something else on the page (g_ldr.req).
   automatic: the loader decided this itself, remember it (LDR_K_AUTO). */
static void run(enum ldr_src first, bool automatic)
{
    char err[80], why[80] = "";
    int alt = -1;
    esp_err_t e = ESP_OK, cmd_err = ESP_FAIL;
    for (int n = 0; !g_ldr.req; n++) {
        enum ldr_src src = ldr_next_src(first, alt, g_ldr.last);
        err[0] = 0;
        if (g_ldr.op) {
            uint8_t t = get_u8(LDR_K_TRIES);
            nvs_set_u8(s_nvs, LDR_K_TRIES, t < 255 ? t + 1 : t);
            set_state(LDR_ST_RUNNING, 0);
        }
        if (src == LDR_SRC_CMD) {
            ldr_msg("downloading (attempt %d)", n + 1);
            e = install_cmd(err, sizeof err);
        } else if (src == LDR_SRC_LAST) {
            ldr_msg("last good release (attempt %d)", n + 1);
            if ((e = install_url(&s_last, false, err, sizeof err)) == ESP_OK) {
                set_cand(&s_last);
                ldr_msg("last good release installed");
            }
        } else {
            const char *ref = first == LDR_SRC_CMD && s_cmd.url[0] ? s_cmd.url : s_last.url[0] ? s_last.url : NULL;
            ldr_msg("looking for the current release");
            e = install_release(first == LDR_SRC_MANIFEST ? NULL : ref, true, err, sizeof err);
        }
        if (e == ESP_OK && !ldr_fs_ok()) {   /* app without pages: take the web FS of the current release */
            const char *ref = s_cmd.url[0] ? s_cmd.url : s_last.url[0] ? s_last.url : NULL;
            e = install_release(ref, false, err, sizeof err);
        }
        if (e == ESP_OK) {
            nvs_erase_key(s_nvs, LDR_K_ABRT);
            nvs_set_u8(s_nvs, LDR_K_AUTO, automatic);
            nvs_commit(s_nvs);
            if (first == LDR_SRC_CMD && src != LDR_SRC_CMD) {   /* the app reports the command as failed */
                char m[LDR_MSG_MAX];
                strlcpy(m, g_ldr.msg, sizeof m);
                ldr_msg("%.40s; %.50s", why, m);
                end_op(LDR_ST_FAILED, cmd_err);
            } else if (automatic && !g_ldr.op) {   /* no command: tell the app why it is another version */
                char m[LDR_MSG_MAX];
                strlcpy(m, g_ldr.msg, sizeof m);
                ldr_msg("the new firmware did not start; %.50s", m);
                set_state(LDR_ST_FAILED, ESP_FAIL);
            } else end_op(LDR_ST_OK, ESP_OK);
            boot_or_say();
            return;
        }
        if (g_ldr.req) break;
        /* another file than announced, or not for this device: asking again is pointless */
        bool hard = e == ESP_ERR_INVALID_CRC || e == ESP_ERR_INVALID_ARG || e == ESP_ERR_INVALID_SIZE;
        if (alt >= 0 || n + 1 >= LDR_TRIES || hard) alt++;
        if (src == LDR_SRC_CMD) { cmd_err = e; strlcpy(why, err, sizeof why); }
        ldr_msg("failed: %s", err);
        if (g_ldr.op) set_state(LDR_ST_RUNNING, e);
        if (first == LDR_SRC_CMD && alt >= 0) {
            /* the old app may still be there untouched: go back to it and let it report the failure */
            if (ldr_fs_ok() && ldr_app_ok()) {
                end_op(LDR_ST_FAILED, e);
                boot_app(false);
                return;
            }
            g_ldr.recovery = true;
        }
        for (int s = ldr_backoff_s(n); s > 0 && !g_ldr.req; s--) vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/* ---- start ---- */
static cJSON *load_blob(nvs_handle_t h, const char *key)
{
    size_t len = 0;
    cJSON *j = NULL;
    if (nvs_get_blob(h, key, NULL, &len) != ESP_OK || len < 2) return NULL;
    char *b = malloc(len + 1);
    if (b && nvs_get_blob(h, key, b, &len) == ESP_OK) { b[len] = 0; j = cJSON_Parse(b); }
    free(b);
    return j;
}

/* app0 is valid, but not the app that wrote the command */
static bool app_replaced(void)
{
    uint8_t from[LDR_FROM_LEN];
    size_t l = sizeof from;
    esp_app_desc_t d;
    return nvs_get_blob(s_nvs, LDR_K_FROM, from, &l) == ESP_OK && l == sizeof from &&
           esp_ota_get_partition_description(ldr_app_part(), &d) == ESP_OK && memcmp(d.app_elf_sha256, from, l);
}

static enum ldr_do decide(void)
{
    uint8_t state = get_u8(LDR_K_STATE);
    struct ldr_in in = {.op = state < LDR_ST_OK ? get_u8(LDR_K_OP) : 0, .ver = get_u8(LDR_K_VER), .abrt = get_u8(LDR_K_ABRT), .autodone = get_u8(LDR_K_AUTO)};
    esp_ota_img_states_t st;
    in.crash = reset_was_crash();
    in.aborted = ldr_app_part() && esp_ota_get_state_partition(ldr_app_part(), &st) == ESP_OK && st == ESP_OTA_IMG_ABORTED;
    in.crashes = s_crashes;
    in.has_last = g_ldr.last;
    if (g_ldr.last && (in.aborted || in.op == LDR_OP_RECOVER)) in.last_same = ldr_app_is(s_last.size, s_last.sha);
    in.running = state == LDR_ST_RUNNING;
    if (in.op && ldr_app_ok()) {
        in.intact = ldr_fs_ok();
        in.replaced = app_replaced();
    }
    enum ldr_do d = ldr_decide(&in);
    printf("loader: op %u%s ver %u intact %d replaced %d aborted %d crash %d/%u abrt %u auto %u last %d same %d -> %d\n", in.op, in.running ? " (taken)" : "", in.ver, in.intact, in.replaced, in.aborted, in.crash,
           in.crashes, in.abrt, in.autodone, in.has_last, in.last_same, d);
    g_ldr.op = in.op;
    if (!in.aborted) {   /* whatever ran before had confirmed itself or was handed over on purpose */
        if (in.abrt) nvs_erase_key(s_nvs, LDR_K_ABRT);
        if (in.autodone && in.op != LDR_OP_RECOVER) nvs_erase_key(s_nvs, LDR_K_AUTO);
    } else if (d == LDR_DO_BOOT_ABORTED) nvs_set_u8(s_nvs, LDR_K_ABRT, in.abrt + 1);
    if (in.op && state == LDR_ST_PENDING) nvs_erase_key(s_nvs, LDR_K_DONE);   /* new command, old bits */
    if (d == LDR_DO_WAIT && state == LDR_ST_PENDING) nvs_set_u8(s_nvs, LDR_K_STATE, LDR_ST_RUNNING);   /* taken: the next start is the app again */
    nvs_commit(s_nvs);
    return d;
}

XZG_CORES_RECORD(CONFIG_FREERTOS_NUMBER_OF_CORES);

void app_main(void)
{
    esp_chip_info_t ci;
    esp_chip_info(&ci);
    g_ldr.cores = ci.cores;
    bool poweron = esp_reset_reason() == ESP_RST_POWERON;
    if (poweron || s_rtc_magic != RTC_MAGIC || s_crashes != ~s_crashes_inv) crash_count(0);
    if (reset_was_crash()) {
        esp_ota_img_states_t st;   /* a crash of a new app ends here too, that one is not ours */
        if (esp_ota_get_state_partition(ldr_app_part(), &st) != ESP_OK || st != ESP_OTA_IMG_ABORTED) crash_count(s_crashes + 1);
    }
    nvs_flash_init();   /* never erased here: it holds the app settings */
    if (nvs_open(LDR_NS, NVS_READWRITE, &s_nvs) == ESP_OK) {
        nvs_set_u8(s_nvs, LDR_K_LPROTO, LDR_PROTO);
        nvs_set_str(s_nvs, LDR_K_LVER, esp_app_get_description()->version);
        /* the token protects a remote start of the loader; whoever switches the power has the device in hand. Without
           this a lost page would lock the owner out. */
        if (poweron) nvs_erase_key(s_nvs, LDR_K_TOKEN);
        size_t l = sizeof g_ldr.tok;
        esp_err_t e = nvs_get_str(s_nvs, LDR_K_TOKEN, g_ldr.tok, &l);
        if (e == ESP_ERR_NVS_NOT_FOUND) g_ldr.tok[0] = 0;
        else if (e != ESP_OK || !ldr_token_valid(g_ldr.tok)) strcpy(g_ldr.tok, "-");   /* damaged: nothing matches */
        l = GHM_MAX;   /* GitHub mirror of the app (General page): every download goes to the mirror host */
        if (nvs_get_str(s_nvs, LDR_K_GHM, g_ghm, &l) != ESP_OK || !ghm_valid(g_ghm)) g_ghm[0] = 0;
        get_img(&s_cmd, LDR_K_URL, LDR_K_SIZE, LDR_K_SHA);
        get_img(&s_cmdfs, LDR_K_FS_URL, LDR_K_FS_SIZE, LDR_K_FS_SHA);
        g_ldr.last = get_img(&s_last, LDR_K_LAST_URL, LDR_K_LAST_SIZE, LDR_K_LAST_SHA) && s_last.has_sha;
    }
    const esp_partition_t *ap = ldr_app_part();
    esp_app_desc_t ad;
    const xzg_layout_t *lay = ap ? ldr_layout(ap->size) : NULL;
    snprintf(g_ldr.variant, sizeof g_ldr.variant, "%s-%umb%s", CONFIG_IDF_TARGET, lay ? lay->flash_mb : 0, xzg_cores_suffix(g_ldr.cores));
    g_ldr.app = ap && esp_ota_get_partition_description(ap, &ad) == ESP_OK;
    ldr_fs_ok();

    enum ldr_do d = decide();
    if (d == LDR_DO_REJECT) {
        ldr_msg("command %u (protocol %u) not supported", g_ldr.op, get_u8(LDR_K_VER));
        end_op(LDR_ST_FAILED, ESP_ERR_NOT_SUPPORTED);
        d = LDR_DO_BOOT;
    }
    if (d == LDR_DO_DROP) {
        if (g_ldr.op == LDR_OP_APP_URL && s_cmd.has_sha && ldr_app_is(s_cmd.size, s_cmd.sha)) {   /* cut between the last write and the result */
            set_cand(&s_cmd);
            ldr_msg("installed");
            end_op(LDR_ST_OK, ESP_OK);
        } else {
            ldr_msg("the loader was restarted, command dropped");
            end_op(LDR_ST_FAILED, ESP_ERR_NOT_FINISHED);
        }
        d = LDR_DO_BOOT;
    }
    if (d == LDR_DO_BOOT || d == LDR_DO_BOOT_ABORTED) boot_or_say();
    else if (d == LDR_DO_PAGE && s_crashes >= LDR_CRASH_MAX) ldr_msg("the loader itself crashed %lu times", (unsigned long)s_crashes);
    get_good();   /* not before: a normal start needs no hash of the app */
    if (d == LDR_DO_PAGE && s_crashes < LDR_CRASH_MAX) {
        g_ldr.crash = true;
        ldr_msg("%s", ldr_crash_text(g_ldr.gver[0], g_ldr.gsame));
    }
    g_ldr.recovery = d != LDR_DO_CMD && d != LDR_DO_WAIT;

    g_http_roots = certs_load();   /* roots ONLY from the certs partition; NULL -> https refused, http+SHA/upload still work */
    cJSON *net = NULL, *hw = NULL;
    nvs_handle_t st;
    if (nvs_open("storage", NVS_READONLY, &st) == ESP_OK) {
        net = load_blob(st, "network-config");
        hw = load_blob(st, "hw-config");
        nvs_close(st);
    }
    net_start(net, hw);
    cJSON_Delete(net);
    cJSON_Delete(hw);
    ldr_web_start();
    if (d == LDR_DO_CMD) run(LDR_SRC_CMD, false);
    else if (d == LDR_DO_LAST) run(LDR_SRC_LAST, true);
    else if (d == LDR_DO_WAIT) ldr_msg("waiting for upload");
    int idle = 0;
    for (;; vTaskDelay(pdMS_TO_TICKS(500))) {
        int r = g_ldr.req;
        g_ldr.req = LDR_REQ_NONE;
        if (r || g_ldr.busy) idle = 0;
        if (r == LDR_REQ_BOOT) {   /* explicit "start the app" */
            if (!ldr_app_ok()) ldr_msg("no bootable app");
            else { ldr_msg("cancelled on the loader page"); end_op(LDR_ST_FAILED, ESP_ERR_NOT_FINISHED); boot_app(true); }
        }
        if (r == LDR_REQ_AUTO) boot_or_say();
        if (r == LDR_REQ_RETRY) {
            if (ldr_parts(g_ldr.op)) run(LDR_SRC_CMD, false);
            else run(g_ldr.last ? LDR_SRC_LAST : LDR_SRC_MANIFEST, false);
        }
        if (r == LDR_REQ_LAST) run(LDR_SRC_LAST, false);
        if (r == LDR_REQ_LATEST) run(LDR_SRC_MANIFEST, false);
        if (r == LDR_REQ_RESTART) {   /* Wi-Fi settings: the upload is still to come */
            if (d == LDR_DO_WAIT && g_ldr.op) { nvs_set_u8(s_nvs, LDR_K_STATE, LDR_ST_PENDING); nvs_commit(s_nvs); }
            vTaskDelay(pdMS_TO_TICKS(500));
            esp_restart();
        }
        if (d == LDR_DO_WAIT && ++idle > LDR_UPLOAD_WAIT * 2) {   /* nobody came: back to the untouched app */
            idle = 0;
            if (g_ldr.op && ldr_fs_ok() && ldr_app_ok()) {
                ldr_msg("no file was uploaded");
                end_op(LDR_ST_FAILED, ESP_ERR_TIMEOUT);
                boot_app(false);
            }
        }
    }
}
