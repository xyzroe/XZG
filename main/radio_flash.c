// Radio firmware flashing: job, HTTPS / upload source, UART takeover, status + SSE (owner: task-D), see radio_flash.h.
#include "radio_flash.h"
#include "config.h"
#if CONFIG_XZG_ZIGBEE_RADIO_FLASH
#include <stdlib.h>
#include <string.h>
#include "zb_flash.h"
#include "zb_radio.h"
#include "radio_flash_logic.h"
#include "radio_info.h"
#include "uarts.h"
#include "zb_ctl.h"
#include "events.h"
#include "access.h"
#include "config.h"
#include "board.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "tls_roots.h"
#include "api.h"
#if CONFIG_XZG_ZIGBEE
#include "driver/uart.h"
#include "zb_core.h"
#include "zb_autodetect.h"
#include "zigbee_glue.h"
#endif
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "radiofw";
extern ThisConfigStruct hwConfig;

#define RF_BUF 2048               // network / upload read buffer
#define RF_URL_MIN_HEAP (60 * 1024) // internal heap needed to start an HTTPS job
#define RF_TASK_STACK 8192          // TLS handshake + engine (fwupdate uses 10 KB with more work on its stack)
#define RF_MAX_REDIRECTS 5
#define RF_HTTP_TIMEOUT_MS 15000
#define RF_STATUS_MAX 640

// One job at a time. s_mtx guards everything the status reads; the job thread owns the rest.
static struct
{
    bool active;      // a job (or an upload check) runs
    bool holds;       // ... and owns the UART (radio_info / bridges keep off)
    volatile bool abort;
    bool entered;     // the write pass got past the bootloader entry (failure leaves the radio there)
    bool tried;       // the write pass tried the bootloader entry
    int uart;         // idx (0 = UART1)
    const char *src, *pass;
    zb_flash_phase_t phase;
    uint32_t done, total;
    char msg[80];
    char chip[24];
    bool has_check;
    zb_fw_check_t check;
    bool has_after;
    int after_role, after_baud;
    int64_t last_ev_ms;
    // URL job parameters
    char url[256];
    char ver[24];     // version to remember after success (API "ver", else from the URL / file name)
    int kind, type;
    bool force;
    // local coordinator UART: coordinator paused, raw UART driver of our own
    bool local;
    int local_baud;
#if CONFIG_XZG_ZIGBEE
    zb_raw_uart_t raw;
    zb_radio_io_t lines, rio;
#endif
} s;
static SemaphoreHandle_t s_mtx;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void lock(void) { xSemaphoreTake(s_mtx, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mtx); }
static int cfg_baud(int idx) { return (idx == 0 ? hwConfig.uart1.baudRate : hwConfig.uart2.baudRate) * 9600; }
static UartConfig *ucfg(int idx) { return idx == 0 ? &hwConfig.uart1 : &hwConfig.uart2; }
static int app_baud(int idx) { return s.local ? s.local_baud : cfg_baud(idx); }
static void get_io(int idx, zb_radio_io_t *io)
{
#if CONFIG_XZG_ZIGBEE
    if (s.local) { *io = s.rio; return; }
#endif
    zb_ctl_io(idx, io);
}

static size_t status_fmt(char *o, size_t size)
{
    lock();
    rfl_status_t t = {
        .state = zb_flash_phase_name(s.phase), .uart = s.src ? s.uart + 1 : 0, .src = s.src, .pass = s.pass,
        .pct = rfl_pct(s.done, s.total), .done = s.done, .total = s.total, .msg = s.msg, .chip = s.chip,
        .has_check = s.has_check, .kind = zb_fw_kind_name(s.check.kind), .family = s.check.family, .size = s.check.size,
        .crc32 = s.check.crc32, .bl_pin = s.check.bl_pin, .bl_level = s.check.bl_level, .bl_enabled = s.check.bl_enabled,
        .sl_signed = s.check.sl_signed, .sl_encrypted = s.check.sl_encrypted, .esp_chip = s.check.esp_chip_id,
        .err = s.check.err, .warn = s.check.warn, .has_after = s.has_after, .after_role = rfl_role_name(s.after_role),
        .after_baud = s.after_baud,
    };
    size_t n = rfl_status_fmt(o, size, &t);
    unlock();
    return n;
}

// SSE "radio_fw" (same JSON as GET status); progress at most ~2/s, state changes always
static void emit(bool force)
{
    int64_t t = now_ms();
    if (!force && t - s.last_ev_ms < 500)
    {
        return;
    }
    s.last_ev_ms = t;
    char *b = malloc(RF_STATUS_MAX);
    if (b && status_fmt(b, RF_STATUS_MAX))
    {
        events_send("radio_fw", b);
        if (force) // automations: phase / state changes only, not progress ticks
        {
            radio_event_emit(s.src ? s.uart + 1 : 0, "fw", b);
        }
    }
    free(b);
}

static void set_state(zb_flash_phase_t ph, const char *msg)
{
    lock();
    s.phase = ph;
    if (msg) { strlcpy(s.msg, msg, sizeof(s.msg)); }
    unlock();
    emit(true);
}

// engine progress: ctx = the pass's check struct (copied for the status, the engine writes it on this thread)
static void on_progress(void *ctx, zb_flash_phase_t ph, uint32_t done, uint32_t total)
{
    lock();
    bool changed = s.phase != ph;
    s.phase = ph;
    s.done = done;
    if (total) { s.total = total; }
    // a failed entry wrote nothing: the coordinator restart (hard reset, BSL released) boots the old app again
    if (ph >= ZB_FLASH_ENTER && ph <= ZB_FLASH_VERIFY && strcmp(s.pass, "write") == 0) { s.tried = true; s.entered = ph > ZB_FLASH_ENTER; }
    if (ctx) { s.check = *(const zb_fw_check_t *)ctx; s.has_check = true; }
    unlock();
    emit(changed);
}

// ---------- UART takeover (same gates as radio_info / the XZG-MT WS pipe) ----------

#if CONFIG_XZG_ZIGBEE
// Local coordinator UART: pause the stack (transport closed), then a raw UART of our own on its pins.
static const char *take_local(int idx)
{
    UartConfig *u = ucfg(idx);
    if (s.type != RFL_TYPE_COORDINATOR) { return "router/thread firmware: switch the port to network mode first"; }
    s.local_baud = (int)zigbee_effective_baud(zigbee_adapter_for_role(u->uartRole));
    if (!zb_core_pause(true, 30000))
    {
        zb_core_pause(false, 0); // withdraw the request: the stack must not stop later with nobody to resume it
        return "local coordinator did not stop";
    }
    s.local = true;
    zb_ctl_io(idx, &s.lines);
    s.raw = (zb_raw_uart_t){.lines = &s.lines, .port = idx ? UART_NUM_2 : UART_NUM_1, .tx = u->txPin, .rx = u->rxPin};
    if (!zb_raw_uart_open(&s.raw, &s.rio, s.local_baud))
    {
        s.local = false;
        zb_core_pause(false, 0);
        return "UART driver failed";
    }
    return NULL;
}
#endif

static const char *take_uart(int idx)
{
    uart_stats_t st;
    bool local = uart_mode(ucfg(idx)) == PORT_MODE_LOCAL;
#if CONFIG_XZG_ZIGBEE
    local = local && zigbee_glue_line() == idx + 1;
#endif
    if (uart_mode(ucfg(idx)) == PORT_MODE_LOCAL && !local)
    {
        return "UART is reserved for the local coordinator";
    }
    if (!local && !uarts_stats(idx, &st))
    {
        return "UART bridge is not running";
    }
    lock();
    s.holds = true; // radio_info skips this UART from now on
    s.local = false;
    unlock();
    if (!radio_info_lock(15000)) // a running probe finishes first
    {
        s.holds = false;
        return "radio probe busy";
    }
    const char *e = NULL;
#if CONFIG_XZG_ZIGBEE
    if (local) { e = take_local(idx); }
    else
#endif
    if (!uarts_probe_begin(idx)) { e = "UART busy (client connected or flash mode)"; }
    if (e)
    {
        radio_info_unlock();
        s.holds = false;
        return e;
    }
    if (!local) { uarts_exclusive(true); } // no new TCP clients, MQTT paused
    zb_ctl_busy(idx, true); // manual pin forcing refused
    radio_info_invalidate(idx, false);
    ESP_LOGW(TAG, "uart%d taken for flashing%s", idx + 1, local ? " (local coordinator paused)" : "");
    return NULL;
}

static void release_uart(int idx)
{
#if CONFIG_XZG_ZIGBEE
    if (s.local) { zb_raw_uart_close(&s.raw); }
    else
#endif
    {
        uarts_set_baud(idx, cfg_baud(idx)); // engines may have switched it
        uarts_exclusive(false);
        uarts_probe_end(idx);
    }
    zb_ctl_busy(idx, false);
    radio_info_unlock();
    lock();
    s.holds = false;
    unlock();
}

// Role + baud from the file type (same storage as the UARTs page / CMD_UART_ROLE), then radio_info reads again.
static void apply_after(int idx)
{
    UartConfig *u = ucfg(idx);
    uart_role_t role = (uart_role_t)s.after_role;
    bool changed = u->uartRole != role;
    u->uartRole = role;
    if (s.after_baud % 9600 == 0 && s.after_baud / 9600 <= 255) { u->baudRate = s.after_baud / 9600; }
    saveHwConfig(&hwConfig);
    uarts_set_baud(idx, s.after_baud);
    zb_ctl_set_role(idx, role);
    if (changed) { radio_info_set_role(idx, role); }
    // local, same stack: identity already re-read while the UART was held (radio_info_reread_held)
    if ((!changed && !s.local) || role == UART_ROLE_RAW) { radio_info_invalidate(idx, true); } // raw: router / RCP firmware-type probe
}

// Cached chip; TI / ESP without one: ROM loader identify (UART owned by the caller).
static void resolve_chip(int idx, int kind, bool may_identify)
{
    char chip[24] = "";
    radio_info_chip(idx, chip, sizeof(chip), NULL);
    // physical RST + BSL lines, whatever the role (a router / RCP leaves the UART raw: zb_ctl_can_bsl() is false there,
    // but the ROM loader sequence of the file's family is driven explicitly)
    int rp = -1, bp = -1;
    zb_ctl_pin_info(idx, &rp, &bp, NULL, NULL);
    if (!chip[0] && may_identify && (kind == RFL_KIND_HEX || kind == RFL_KIND_BIN) && (zb_ctl_can_bsl(idx) || (rp >= 0 && bp >= 0)))
    {
        zb_radio_io_t io;
        uint8_t ie[8];
        get_io(idx, &io);
        bool ok = kind == RFL_KIND_HEX ? zb_radio_ti_identify(&io, chip, sizeof(chip), ie)
                                       : zb_radio_esp_identify(&io, chip, sizeof(chip), app_baud(idx));
        if (!ok) { chip[0] = 0; }
        vTaskDelay(pdMS_TO_TICKS(500)); // application boots after "run"
    }
    lock();
    strlcpy(s.chip, chip, sizeof(s.chip));
    unlock();
}

// ---------- one streamed pass ----------

typedef int (*rd_fn)(void *ctx, uint8_t *buf, size_t n); // > 0 bytes, 0 end, < 0 error

static void fail_msg(zb_fw_check_t *chk, const char *m)
{
    if (!chk->err[0]) { strlcpy(chk->err, m, sizeof(chk->err)); }
}

// 0 = ok. chk is complete afterwards (err says why on failure).
static int do_pass(int idx, bool dry, uint32_t expect, rd_fn rd, void *rctx, uint32_t total, uint8_t *buf, zb_fw_check_t *chk)
{
    zb_radio_io_t io;
    get_io(idx, &io);
    lock();
    s.pass = dry ? "check" : "write";
    s.done = 0;
    s.total = total;
    s.phase = ZB_FLASH_CHECK;
    unlock();
    emit(true);
    memset(chk, 0, sizeof(*chk));
    // never a file of another chip family (not even forced): the wrong bootloader entry can strand the radio
    uart_role_t role = ucfg(idx)->uartRole;
    const char *c = s.chip;
    int fam = !strncmp(c, "CC", 2) ? RFL_KIND_HEX : !strncmp(c, "EFR32", 5) ? RFL_KIND_GBL : !strncmp(c, "ESP32", 5) ? RFL_KIND_BIN
            : role == UART_ROLE_ZSTACK ? RFL_KIND_HEX : role == UART_ROLE_EZSP ? RFL_KIND_GBL : role == UART_ROLE_ZBOSS ? RFL_KIND_BIN : 0;
    if (fam && fam != s.kind)
    {
        fail_msg(chk, "file type does not fit this radio chip");
        return -1;
    }
    zb_flash_cfg_t cfg = {
        .io = dry ? NULL : &io, .kind = (zb_fw_kind_t)s.kind, .dry_run = dry, .force = s.force, .chip = s.chip,
        .total = total, .bl_pin = -1, .bl_level = -1, .app_baud = app_baud(idx), .expect_crc32 = expect,
        .progress = on_progress, .ctx = chk,
    };
    zb_flash_t *j = zb_flash_begin(&cfg, chk);
    if (!j)
    {
        fail_msg(chk, "out of memory");
        return -1;
    }
    uint32_t got = 0;
    bool bad = false;
    while (!bad)
    {
        int n = rd(rctx, buf, RF_BUF);
        if (n == 0) { break; }
        if (n < 0) { fail_msg(chk, "transfer failed"); bad = true; break; }
        got += (uint32_t)n;
        if (got > total) { fail_msg(chk, "more data than Content-Length"); bad = true; break; }
        if (s.abort) { fail_msg(chk, "aborted"); bad = true; break; }
        if (zb_flash_feed(j, buf, (size_t)n) < 0) { fail_msg(chk, "file rejected"); bad = true; break; }
        if (dry) { on_progress(chk, ZB_FLASH_CHECK, got, total); }
        taskYIELD();
    }
    if (!bad && got != total)
    {
        fail_msg(chk, "truncated transfer");
        bad = true;
    }
    int r = zb_flash_end(j, bad);
    if (!bad && r != 0) { fail_msg(chk, "flashing failed"); }
    lock();
    s.check = *chk;
    s.has_check = true;
    unlock();
    return bad || r != 0 ? -1 : 0;
}

// End of a write job (UART still owned): release, then role/baud on success or a recoverable error state.
static void finish(int idx, int r, const zb_fw_check_t *chk)
{
    bool entered = s.entered, tried = s.tried, local = s.local;
    int role0 = ucfg(idx)->uartRole;
#if CONFIG_XZG_ZIGBEE
    // local, same stack: read board / bootloader / stack type again before the coordinator takes the UART back
    if (r == 0 && local && s.after_role == role0 && s.after_baud == s.local_baud)
    {
        radio_info_reread_held(idx, &s.rio, s.local_baud);
    }
#endif
    release_uart(idx);
    if (r == 0)
    {
        apply_after(idx);
        radio_info_set_flashed(idx, rfl_type_name(s.type), s.ver);
        // local coordinator: same stack and baud -> resume it; otherwise it starts with the new role after a reboot
        bool same = (int)ucfg(idx)->uartRole == role0 && s.after_baud == s.local_baud;
        set_state(ZB_FLASH_DONE, local && !same ? "done, restarting" : "done");
#if CONFIG_XZG_ZIGBEE
        if (local && same) { zb_core_pause(false, 0); }
#endif
        if (local && !same) { schedule_restart(); }
    }
    else
    {
        // in the bootloader: forget the identity, no re-probe (the user flashes again); otherwise read it again
        if (!entered && tried && !local) { zb_ctl_run(idx, ZB_SEQ_RUN); } // entry failed: back to the old app (local: the coordinator restart resets it)
        radio_info_invalidate(idx, !entered);
        if (entered) { radio_info_set_flashed(idx, "", ""); } // the old image is (partly) erased
#if CONFIG_XZG_ZIGBEE
        if (local && !entered) { zb_core_pause(false, 0); } // radio untouched: the coordinator goes on
#endif
        lock();
        if (entered) { strlcpy(s.msg, local ? "radio is in its bootloader, flash again (coordinator paused)" : "radio is in its bootloader, flash again", sizeof(s.msg)); }
        else { strlcpy(s.msg, chk->err[0] ? chk->err : "failed", sizeof(s.msg)); }
        s.phase = ZB_FLASH_ERROR;
        unlock();
        emit(true);
    }
    if (s.chip[0]) { radio_info_keep_chip(idx, s.chip); } // same chip (also after a refusal: a later check pass still knows it)
    ESP_LOGW(TAG, "uart%d: %s (%s)", idx + 1, r == 0 ? "flashed" : "failed", chk->err);
    lock();
    s.active = false;
    unlock();
}

// ---------- URL source ----------

typedef struct
{
    esp_http_client_handle_t hc;
} url_rd_t;

static int url_read(void *ctx, uint8_t *buf, size_t n)
{
    int r = esp_http_client_read(((url_rd_t *)ctx)->hc, (char *)buf, (int)n);
    return r < 0 ? -1 : r;
}

// GET with redirects (https only); returns the client positioned at the body, or NULL with err.
extern SystemConfigStruct systemCfg;

static esp_http_client_handle_t url_open(const char *url, uint32_t *len, char *err, size_t esz)
{
    char gh[GHM_MAX + sizeof(s.url)];
    static ghm_rel_t rel; // one radio job at a time
    rel.loc[0] = '\0';
    esp_http_client_config_t cfg = {
        .url = ghm_url(systemCfg.ghMirror, url, gh, sizeof(gh)), // GitHub mirror (ghmirror.h)
        .crt_bundle_attach = esp_crt_bundle_attach, // roots of the certs partition (tls_roots.c)
        .timeout_ms = RF_HTTP_TIMEOUT_MS,
        .buffer_size = 1024,
        .buffer_size_tx = 2048,
        .event_handler = ghm_http_event, // keeps a relative Location (ghproxy.net) for ghm_follow
        .user_data = &rel,
    };
    esp_http_client_handle_t hc = esp_http_client_init(&cfg);
    if (!hc)
    {
        strlcpy(err, "HTTP client: no memory", esz);
        return NULL;
    }
    for (int hop = 0; hop <= RF_MAX_REDIRECTS; hop++)
    {
        esp_err_t e = tls_roots_ok() ? esp_http_client_open(hc, 0) : ESP_FAIL;
        if (e != ESP_OK)
        {
            int tc = 0, tf = 0;
            esp_http_client_get_and_clear_last_tls_error(hc, &tc, &tf);
            const char *why = tls_roots_why(tc, tf); // a host whose CA is not in the certs partition: say so
            if (why)
                snprintf(err, esz, "%s", why);
            else
                snprintf(err, esz, "connect failed: %s", esp_err_to_name(e));
            break;
        }
        int64_t cl = esp_http_client_fetch_headers(hc);
        int st = esp_http_client_get_status_code(hc);
        if (st == 200)
        {
            if (cl <= 0 || cl > rfl_size_limit(s.kind))
            {
                snprintf(err, esz, cl <= 0 ? "no Content-Length" : "file too big");
                break;
            }
            *len = (uint32_t)cl;
            return hc;
        }
        if (st != 301 && st != 302 && st != 303 && st != 307 && st != 308)
        {
            snprintf(err, esz, "HTTP %d", st);
            break;
        }
        esp_http_client_flush_response(hc, NULL);
        e = ghm_follow(hc, &rel, systemCfg.ghMirror); // relative Location kept; a GitHub CDN target goes to the mirror too
        esp_http_client_close(hc);
        char loc[260] = "";
        esp_http_client_get_url(hc, loc, sizeof(loc));
        if (e != ESP_OK || strncmp(loc, "https://", 8) != 0)
        {
            strlcpy(err, "bad redirect (https only)", esz);
            esp_http_client_cleanup(hc);
            return NULL;
        }
        if (hop == RF_MAX_REDIRECTS) { strlcpy(err, "too many redirects", esz); }
    }
    esp_http_client_cleanup(hc);
    return NULL;
}

static int url_pass(int idx, bool dry, uint32_t expect, uint8_t *buf, zb_fw_check_t *chk)
{
    uint32_t len = 0;
    char err[64] = "";
    url_rd_t rd = {.hc = url_open(s.url, &len, err, sizeof(err))};
    if (!rd.hc)
    {
        memset(chk, 0, sizeof(*chk));
        strlcpy(chk->err, err, sizeof(chk->err));
        return -1;
    }
    int r = do_pass(idx, dry, expect, url_read, &rd, len, buf, chk);
    esp_http_client_cleanup(rd.hc);
    return r;
}

static void url_task(void *arg)
{
    int idx = s.uart;
    zb_fw_check_t *chk = calloc(1, sizeof(*chk));
    uint8_t *buf = malloc(RF_BUF);
    int r = -1;
    const char *e = !chk || !buf ? "out of memory" : take_uart(idx);
    if (e)
    {
        lock();
        strlcpy(s.msg, e, sizeof(s.msg));
        s.phase = ZB_FLASH_ERROR;
        s.active = false;
        unlock();
        emit(true);
        free(chk);
        free(buf);
        vTaskDelete(NULL);
        return;
    }
    resolve_chip(idx, s.kind, true);
    uint32_t expect = 0;
    if (s.kind == RFL_KIND_HEX) // TI: dry run first (CCFG sits at the end), the write pass must give the same CRC
    {
        r = url_pass(idx, true, 0, buf, chk);
        expect = chk->crc32;
        if (r == 0 && !expect) { fail_msg(chk, "no CRC from the check pass"); r = -1; }
    }
    else
    {
        r = 0;
    }
    if (r == 0)
    {
        r = url_pass(idx, false, expect, buf, chk);
    }
    finish(idx, r, chk);
    free(chk);
    free(buf);
    vTaskDelete(NULL);
}

// ---------- HTTP ----------

static esp_err_t send_status(httpd_req_t *req)
{
    char *b = malloc(RF_STATUS_MAX);
    if (!b || !status_fmt(b, RF_STATUS_MAX))
    {
        free(b);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
    }
    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_sendstr(req, b);
    free(b);
    return r;
}

static esp_err_t send_error(httpd_req_t *req, const char *status, const char *msg)
{
    char b[120];
    size_t p = (size_t)snprintf(b, sizeof(b), "{\"error\":\"");
    p = rfl_esc(b, p, sizeof(b) - 3, msg);
    strlcpy(b + p, "\"}", sizeof(b) - p);
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, b);
}

static bool confirmed(httpd_req_t *req)
{
    char h[8] = "";
    return httpd_req_get_hdr_value_str(req, "X-Confirm", h, sizeof(h)) == ESP_OK && strcmp(h, "radio") == 0;
}

static int q_int(const char *q, const char *key, int def)
{
    char v[12];
    return q && httpd_query_key_value(q, key, v, sizeof(v)) == ESP_OK ? atoi(v) : def;
}

static bool uart_ok(int idx) { return idx >= 0 && idx < RADIO_UARTS && uart_cfg_on(ucfg(idx)); }

// claims the job slot; false = busy
static bool claim(int idx, const char *src, int kind, int type, int baud, bool force)
{
    lock();
    if (s.active)
    {
        unlock();
        return false;
    }
    s.active = true;
    s.holds = false;
    s.local = false;
    s.abort = false;
    s.entered = false;
    s.tried = false;
    s.uart = idx;
    s.src = src;
    s.pass = "check";
    s.phase = ZB_FLASH_CHECK;
    s.done = s.total = 0;
    s.msg[0] = s.chip[0] = 0;
    s.has_check = false;
    memset(&s.check, 0, sizeof(s.check));
    s.kind = kind;
    s.type = type;
    s.force = force;
    s.has_after = true;
    s.after_role = rfl_after_role(type, kind);
    s.after_baud = baud ? baud : cfg_baud(idx);
    unlock();
    return true;
}

static esp_err_t h_status(httpd_req_t *req) { return send_status(req); }

static esp_err_t h_abort(httpd_req_t *req)
{
    if (!confirmed(req)) { return send_error(req, "403 Forbidden", "X-Confirm: radio required"); }
    s.abort = true;
    return send_status(req);
}

// POST /api/radiofw/start?uart=N  {"url","kind","type","baud","force"}
static esp_err_t h_start(httpd_req_t *req)
{
    if (!confirmed(req)) { return send_error(req, "403 Forbidden", "X-Confirm: radio required"); }
    char q[64] = "";
    httpd_req_get_url_query_str(req, q, sizeof(q));
    int idx = q_int(q, "uart", 0) - 1;
    if (req->content_len == 0 || req->content_len > 512) { return send_error(req, "400 Bad Request", "body"); }
    char body[513];
    size_t got = 0;
    while (got < req->content_len)
    {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) { continue; }
        if (n <= 0) { return ESP_FAIL; }
        got += (size_t)n;
    }
    body[got] = 0;
    cJSON *j = cJSON_Parse(body);
    const cJSON *u = cJSON_GetObjectItem(j, "url");
    const char *url = cJSON_IsString(u) ? u->valuestring : NULL;
    const cJSON *jk = cJSON_GetObjectItem(j, "kind"), *jt = cJSON_GetObjectItem(j, "type"), *jb = cJSON_GetObjectItem(j, "baud");
    int kind = rfl_kind_from_name(cJSON_IsString(jk) ? jk->valuestring : NULL);
    int type = rfl_type_from_name(cJSON_IsString(jt) ? jt->valuestring : NULL);
    int baud = cJSON_IsNumber(jb) ? jb->valueint : 0;
    bool force = cJSON_IsTrue(cJSON_GetObjectItem(j, "force"));
    const char *bad = !j ? "bad JSON" : !uart_ok(idx) ? "bad uart" : !rfl_url_valid(url) ? "bad url (https only)"
                    : kind == RFL_KIND_UNKNOWN ? "bad kind" : type == RFL_TYPE_UNKNOWN ? "bad type"
                    : baud && !rfl_baud_valid(baud) ? "bad baud" : NULL;
    if (!bad && heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < RF_URL_MIN_HEAP) { bad = "low memory for HTTPS"; }
    if (bad)
    {
        cJSON_Delete(j);
        return send_error(req, "400 Bad Request", bad);
    }
    if (!claim(idx, "url", kind, type, baud, force))
    {
        cJSON_Delete(j);
        return send_error(req, "409 Conflict", "busy");
    }
    strlcpy(s.url, url, sizeof(s.url));
    const cJSON *jv = cJSON_GetObjectItem(j, "ver");
    rfl_ver(cJSON_IsString(jv) ? jv->valuestring : NULL, s.url, s.ver, sizeof(s.ver));
    cJSON_Delete(j);
    if (xTaskCreate(url_task, "radiofw", RF_TASK_STACK, NULL, 4, NULL) != pdPASS)
    {
        lock();
        s.active = false;
        s.phase = ZB_FLASH_ERROR;
        strlcpy(s.msg, "no memory for the task", sizeof(s.msg));
        unlock();
        return send_error(req, "500 Internal Server Error", "no memory");
    }
    emit(true);
    httpd_resp_set_status(req, "202 Accepted");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

typedef struct
{
    httpd_req_t *req;
    uint32_t left;
} up_rd_t;

static int up_read(void *ctx, uint8_t *buf, size_t n)
{
    up_rd_t *u = ctx;
    if (!u->left) { return 0; }
    for (int tries = 0; tries < 5; tries++)
    {
        int r = httpd_req_recv(u->req, (char *)buf, n < u->left ? n : u->left);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) { continue; }
        if (r <= 0) { return -1; }
        u->left -= (uint32_t)r;
        return r;
    }
    return -1;
}

// last successful upload check pass: a 2-pass (HEX) write must match it, else a refused file would be streamed
// into the chip before its final checks (end of file) run
static struct
{
    bool valid, force;
    int uart, kind;
    uint32_t size, crc;
} s_ok;

// POST /api/radiofw/upload?uart=N&pass=check|write&kind=..&type=..&baud=B&force=0|1[&crc=8hex], body = the file
static esp_err_t h_upload(httpd_req_t *req)
{
    if (!confirmed(req)) { return send_error(req, "403 Forbidden", "X-Confirm: radio required"); }
    char q[256] = "", v[24];
    httpd_req_get_url_query_str(req, q, sizeof(q));
    int idx = q_int(q, "uart", 0) - 1, baud = q_int(q, "baud", 0);
    bool force = q_int(q, "force", 0) == 1;
    bool dry = httpd_query_key_value(q, "pass", v, sizeof(v)) == ESP_OK && strcmp(v, "check") == 0;
    bool write = !dry && strcmp(v, "write") == 0;
    int kind = httpd_query_key_value(q, "kind", v, sizeof(v)) == ESP_OK ? rfl_kind_from_name(v) : RFL_KIND_UNKNOWN;
    int type = httpd_query_key_value(q, "type", v, sizeof(v)) == ESP_OK ? rfl_type_from_name(v) : RFL_TYPE_UNKNOWN;
    uint32_t crc = 0;
    bool has_crc = httpd_query_key_value(q, "crc", v, sizeof(v)) == ESP_OK && rfl_crc_parse(v, &crc);
    const char *bad = !uart_ok(idx) ? "bad uart" : !dry && !write ? "bad pass" : kind == RFL_KIND_UNKNOWN ? "bad kind"
                    : type == RFL_TYPE_UNKNOWN ? "bad type" : baud && !rfl_baud_valid(baud) ? "bad baud"
                    : req->content_len == 0 ? "no Content-Length" : req->content_len > rfl_size_limit(kind) ? "file too big"
                    : write && kind == RFL_KIND_HEX && !has_crc ? "crc of the check pass required"
                    : write && kind == RFL_KIND_HEX && (!s_ok.valid || s_ok.uart != idx || s_ok.kind != kind
                                                        || s_ok.size != req->content_len || s_ok.crc != crc || s_ok.force != force)
                        ? "no passed check of this file, run the check pass first" : NULL;
    if (bad) { return send_error(req, "400 Bad Request", bad); }
    if (!claim(idx, "upload", kind, type, baud, force)) { return send_error(req, "409 Conflict", "busy"); }
    rfl_ver(httpd_query_key_value(q, "ver", v, sizeof(v)) == ESP_OK ? v : NULL, NULL, s.ver, sizeof(s.ver));
    zb_fw_check_t *chk = calloc(1, sizeof(*chk));
    uint8_t *buf = malloc(RF_BUF);
    const char *e = !chk || !buf ? "out of memory" : dry ? NULL : take_uart(idx);
    if (e)
    {
        lock();
        strlcpy(s.msg, e, sizeof(s.msg));
        s.phase = ZB_FLASH_ERROR;
        s.active = false;
        unlock();
        free(chk);
        free(buf);
        emit(true);
        return send_error(req, "409 Conflict", e);
    }
    resolve_chip(idx, kind, !dry);
    up_rd_t rd = {.req = req, .left = (uint32_t)req->content_len};
    if (!dry) { s_ok.valid = false; } // one write per passed check
    int r = do_pass(idx, dry, has_crc ? crc : 0, up_read, &rd, (uint32_t)req->content_len, buf, chk);
    if (dry)
    {
        s_ok.valid = r == 0;
        s_ok.uart = idx;
        s_ok.kind = kind;
        s_ok.force = force;
        s_ok.size = (uint32_t)req->content_len;
        s_ok.crc = r == 0 ? chk->crc32 : 0;
        lock();
        s.phase = r == 0 ? ZB_FLASH_DONE : ZB_FLASH_ERROR;
        strlcpy(s.msg, r == 0 ? "check ok" : chk->err, sizeof(s.msg));
        s.active = false;
        unlock();
        emit(true);
    }
    else
    {
        finish(idx, r, chk);
    }
    free(chk);
    free(buf);
    return send_status(req);
}


esp_err_t radio_flash_register(httpd_handle_t server)
{
    if (!s_mtx && !(s_mtx = xSemaphoreCreateMutex()))
    {
        return ESP_ERR_NO_MEM;
    }
    s.phase = ZB_FLASH_IDLE;
    static const struct
    {
        const char *uri;
        httpd_method_t m;
        esp_err_t (*h)(httpd_req_t *);
    } T[] = {
        {"/api/radiofw/status", HTTP_GET, h_status},
        {"/api/radiofw/start", HTTP_POST, h_start},
        {"/api/radiofw/upload", HTTP_POST, h_upload},
        {"/api/radiofw/abort", HTTP_POST, h_abort},
    };
    for (size_t i = 0; i < sizeof(T) / sizeof(T[0]); i++)
    {
        httpd_uri_t u = {.uri = T[i].uri, .method = T[i].m, .handler = T[i].h};
        esp_err_t e = access_register(server, &u);
        if (e != ESP_OK) { return e; }
    }
    return ESP_OK;
}

bool radio_flash_busy(int uart_idx)
{
    return s.holds && (uart_idx < 0 || uart_idx == s.uart);
}

cJSON *radio_flash_status_json(void)
{
    char *b = s_mtx ? malloc(RF_STATUS_MAX) : NULL;
    cJSON *o = b && status_fmt(b, RF_STATUS_MAX) ? cJSON_Parse(b) : NULL;
    free(b);
    return o ? o : cJSON_CreateObject();
}
#endif
