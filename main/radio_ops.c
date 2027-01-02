// Radio tools job, UART gates, HTTP API, SSE (see radio_ops.h, contract: radio-scan PLAN2 section 8).
#include "radio_ops.h"
#include "radio_ops_logic.h"
#include <stdlib.h>
#include <string.h>
#include "access.h"
#include "board.h"
#include "config.h"
#include "events.h"
#include "radio_info.h"
#include "radio_scan.h"
#include "uarts.h"
#include "zb_ctl.h"
#include "cJSON.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#if CONFIG_XZG_ZIGBEE_RADIO_FLASH
#include "radio_flash.h"
#endif
#include "zb_nv.h"
#include "zb_ieee.h"
#include "nvs.h"
#include "zb_radio.h"
#if CONFIG_XZG_ZIGBEE_RADIO_BACKUP
#include "zb_backup.h"
#include <time.h>
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#define RO_BACKUP 1
#else
#define RO_BACKUP 0
#endif
#if CONFIG_XZG_ZIGBEE
#include "zb_lend.h"
#include "zb_core.h"
#include "zb_autodetect.h"
#include "driver/uart.h"
#include "zigbee_glue.h"
#define RO_LOCAL 1
#else
#define RO_LOCAL 0
#endif

static const char *TAG = "radioops";
extern ThisConfigStruct hwConfig;

typedef enum { RO_MODE_OFF = 0, RO_MODE_BRIDGE, RO_MODE_LOCAL } ro_mode_t;
typedef struct { ro_mode_t mode; zb_radio_proto_t proto; const char *busy; } ro_caps_t;

static SemaphoreHandle_t s_mtx;
static struct
{
    ro_status_t st;
    bool active;
    ro_mode_t mode;
    zb_radio_proto_t proto;
    int level;          // erase
    bool clear_devices; // erase, local mode
    ro_ieee_req_t ieee; // ieee write
    int last_id;
    ro_buf_t bk;        // backup: the file until its download; restore: the upload until the job read it
    int bk_id;          // job id the backup file belongs to (0: none)
    int64_t bk_t;       // when it was made (dropped after RO_BK_TTL_US unread)
    char bk_ieee[17];
} s;

static void lock(void) { xSemaphoreTake(s_mtx, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mtx); }
static UartConfig *ucfg(int idx) { return idx == 0 ? &hwConfig.uart1 : &hwConfig.uart2; }
bool radio_ops_busy(void) { return s.active; }

static zb_radio_proto_t role_proto(uart_role_t r)
{
    return r == UART_ROLE_EZSP ? ZB_RADIO_EZSP : r == UART_ROLE_ZSTACK ? ZB_RADIO_ZSTACK : r == UART_ROLE_ZBOSS ? ZB_RADIO_ZBOSS : ZB_RADIO_ANY;
}
static const char *proto_name(zb_radio_proto_t p)
{
    return p == ZB_RADIO_EZSP ? "ezsp" : p == ZB_RADIO_ZSTACK ? "zstack" : p == ZB_RADIO_ZBOSS ? "zboss" : "none";
}

static bool flashing(int idx)
{
#if CONFIG_XZG_ZIGBEE_RADIO_FLASH
    return radio_flash_busy(idx);
#else
    (void)idx;
    return false;
#endif
}

static ro_caps_t caps_of(int idx)
{
    UartConfig *u = ucfg(idx);
    ro_caps_t c = {.mode = RO_MODE_OFF, .proto = role_proto(u->uartRole)};
    uart_stats_t st;
    if (uart_cfg_on(u) && uart_mode(u) == PORT_MODE_LOCAL)
    {
#if RO_LOCAL
        if (zigbee_glue_line() == idx + 1)
        {
            zb_lend_info_t li;
            zb_lend_info(&li);
            if (li.proto != ZB_RADIO_ANY && li.lendable)
            {
                c.mode = RO_MODE_LOCAL;
                c.proto = li.proto;
            }
        }
#endif
    }
    else if (uart_cfg_on(u) && uarts_stats(idx, &st))
    {
        c.mode = RO_MODE_BRIDGE;
        c.busy = uarts_clients() > 0 ? "client" : uarts_flash_mode() ? "flash" : NULL;
    }
    if (!c.busy && (radio_scan_running() || radio_scan_busy(-1))) { c.busy = "scan"; }
    if (!c.busy && flashing(idx)) { c.busy = "flash"; }
    if (!c.busy && s.active) { c.busy = "op"; }
    return c;
}

// ---------- SSE / status ----------

static void emit(const char *t)
{
    char b[160];
    lock();
    snprintf(b, sizeof(b), "{\"id\":%d,\"op\":\"%s\",\"t\":\"%s\",\"progress\":%d,\"step\":\"%s\",\"error\":\"%s\"}", s.st.id, ro_op_name(s.st.op), t,
             s.st.progress, s.st.step, s.st.error);
    unlock();
    events_send("radioops", b);
}

static void on_progress(int pct, const char *step, void *ctx)
{
    (void)ctx;
    lock();
    s.st.progress = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    size_t i = 0;
    for (; step && step[i] && i < sizeof(s.st.step) - 1; i++) { s.st.step[i] = step[i] == '"' || step[i] == '\\' ? ' ' : step[i]; }
    s.st.step[i] = 0;
    unlock();
    emit("progress");
}

// ---------- radio access ----------

typedef int (*ro_cmd_fn)(zb_radio_proto_t p, const zb_radio_cmd_t *t, void *arg);
typedef int (*ro_io_fn)(const zb_radio_io_t *io, void *arg);

// bridge: radio_info lock + probe gate (no TCP client) around fn on the raw UART
static int with_bridge(int idx, ro_io_fn fn, void *arg, const char **busy)
{
    if (!radio_info_lock(2000)) { *busy = "scan"; return ZB_NV_ERR_BUSY; }
    if (!uarts_probe_begin(idx))
    {
        radio_info_unlock();
        *busy = uarts_clients() > 0 ? "client" : uarts_flash_mode() ? "flash" : "pipe";
        return ZB_NV_ERR_BUSY;
    }
    zb_ctl_busy(idx, true);
    zb_radio_io_t io;
    zb_ctl_io(idx, &io);
    int r = fn(&io, arg);
    zb_ctl_busy(idx, false);
    uarts_probe_end(idx);
    radio_info_unlock();
    return r;
}

typedef struct { zb_radio_proto_t p; ro_cmd_fn fn; void *arg; } ro_sess_t;
static int sess_io(const zb_radio_io_t *io, void *arg)
{
    ro_sess_t *x = arg;
    return zb_radio_session(io, x->p, x->fn, x->arg);
}

// command-level op in either mode (local: lend from the running coordinator)
static int with_cmd(int idx, ro_mode_t mode, zb_radio_proto_t p, ro_cmd_fn fn, void *arg, const char **busy)
{
#if RO_LOCAL
    if (mode == RO_MODE_LOCAL)
    {
        zb_radio_cmd_t t;
        int r = zb_lend_begin(&t);
        if (r) { *busy = r == -2 ? "op" : NULL; return r == -2 ? ZB_NV_ERR_BUSY : ZB_NV_ERR_UNSUPPORTED; }
        r = fn(p, &t, arg);
        zb_lend_end();
        return r;
    }
#endif
    (void)mode;
    ro_sess_t x = {.p = p, .fn = fn, .arg = arg};
    return with_bridge(idx, sess_io, &x, busy);
}

// ---------- per-UART IEEE knowledge (NVS "radioops"/"ieN"): TI factory + CCFG from the last CCFG read, own NV override ----------
typedef struct { uint8_t fac[8], ccfg[8], own[8]; } ro_iek_t;
static ro_iek_t s_iek[2];
static bool s_iek_loaded;

static void iek_load(void)
{
    if (s_iek_loaded) { return; }
    s_iek_loaded = true;
    nvs_handle_t h;
    if (nvs_open("radioops", NVS_READONLY, &h) != ESP_OK) { return; }
    for (int i = 0; i < 2; i++)
    {
        char k[4] = {'i', 'e', (char)('1' + i), 0};
        size_t n = sizeof(ro_iek_t);
        if (nvs_get_blob(h, k, &s_iek[i], &n) != ESP_OK || n != sizeof(ro_iek_t)) { memset(&s_iek[i], 0, sizeof(ro_iek_t)); }
    }
    nvs_close(h);
}

// not a setting: chip-bound, intentionally not in backup (tools/test/restore_test.sh allow-lists this one write)
static void iek_save(int idx)
{
    nvs_handle_t h;
    if (nvs_open("radioops", NVS_READWRITE, &h) != ESP_OK) { return; }
    char k[4] = {'i', 'e', (char)('1' + idx), 0};
    nvs_set_blob(h, k, &s_iek[idx], sizeof(ro_iek_t));
    nvs_commit(h);
    nvs_close(h);
}

// address in use read right after a change (same transport), for the radio info cache
static uint8_t s_after[8];
static bool s_after_ok;
static int after_cmd(zb_radio_proto_t p, const zb_radio_cmd_t *t, void *arg)
{
    (void)arg;
    zb_ieee_info_t o;
    memset(&o, 0, sizeof(o));
    if (zb_ieee_read(p, t, &o) == ZB_NV_OK && !ro_ieee_blank(o.active))
    {
        memcpy(s_after, o.active, 8);
        s_after_ok = true;
    }
    return ZB_NV_OK;
}

// ---------- ops ----------

static int ieee_cmd(zb_radio_proto_t p, const zb_radio_cmd_t *t, void *arg);

static int erase_io(const zb_radio_io_t *io, void *arg)
{
    (void)arg;
    int r = zb_nv_erase_uart(io, s.proto, (zb_nv_level_t)s.level, ZB_NV_CONFIRM_ERASE, on_progress, NULL);
    // optional new IEEE (local mode): written in the same paused window, before the coordinator forms a network
    // again (with the coordinator running the chip is never empty long enough for a separate IEEE write)
    if (r == ZB_NV_OK && s.ieee.method == RO_M_NV) { r = zb_radio_session(io, s.proto, ieee_cmd, NULL); }
    else if (r == ZB_NV_OK) { zb_radio_session(io, s.proto, after_cmd, NULL); } // best effort: the address in use now
    return r;
}

static int ieee_cmd(zb_radio_proto_t p, const zb_radio_cmd_t *t, void *arg)
{
    (void)arg;
    // report "unsupported" before the network guard: a chip without the method (e.g. EZSP NCP without the token
    // interface) answered "has_network" while the write could never work anyway
    zb_ieee_info_t o;
    memset(&o, 0, sizeof(o));
    int e = zb_ieee_read(p, t, &o);
    if (e == ZB_NV_ERR_UNSUPPORTED) { return e; }
    if (!e && (s.ieee.method == RO_M_NV || s.ieee.method == RO_M_CLEAR) && !o.can_nv) { return ZB_NV_ERR_UNSUPPORTED; }
    if (!e && s.ieee.method == RO_M_MFG && !o.can_mfg) { return ZB_NV_ERR_UNSUPPORTED; }
    int r = s.ieee.method == RO_M_CLEAR ? zb_ieee_clear(p, t, ZB_IEEE_CONFIRM, 0)
            : zb_ieee_write(p, t, (zb_ieee_method_t)s.ieee.method, s.ieee.ieee, s.ieee.method == RO_M_MFG ? s.ieee.again : NULL,
                            ZB_IEEE_CONFIRM, s.ieee.method == RO_M_MFG ? ZB_IEEE_CONFIRM_PERMANENT : 0, 0);
    if (r == ZB_NV_OK || r == ZB_NV_ERR_VERIFY) { after_cmd(p, t, NULL); }
    return r;
}

#if CONFIG_XZG_ZIGBEE_RADIO_FLASH
// After a ROM bootloader session the chip is reset into Z-Stack, which needs about 1.5-3 s to boot; a ZNP frame
// sent earlier is lost (the next IEEE / NV op failed with "io"). Wait until SYS_PING answers (each try waits 700 ms).
static void zstack_wait_ready(const zb_radio_io_t *io)
{
    for (int i = 0; i < 8; i++)
    {
        if (zb_radio_znp_ping(io, NULL)) { return; }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    ESP_LOGW(TAG, "Z-Stack did not answer after the bootloader");
}

static int ccfg_io(const zb_radio_io_t *io, void *arg)
{
    (void)arg;
    int r = zb_ieee_ccfg_write(io, s.ieee.ieee, ZB_IEEE_CONFIRM, ZB_IEEE_CONFIRM_CCFG, on_progress, NULL);
    zstack_wait_ready(io);
    return r;
}
#endif

#if RO_LOCAL
// local erase: the coordinator's saved network no longer exists in the chip; optionally its device list too
static void local_after_erase(void)
{
    zb_core_forget_network();
    if (!s.clear_devices) { return; }
    uint64_t ids[64];
    int n;
    do
    {
        n = 0;
        zb_core_lock();
        for (int i = 0; i < zb_dev_count() && n < 64; i++)
        {
            zb_device_t *d = zb_dev_at(i);
            if (d && !d->removed) { ids[n++] = d->ieee; }
        }
        zb_core_unlock();
        for (int i = 0; i < n; i++) { zb_cmd_post(ZB_CMD_REMOVE, ids[i], 0, NULL, 0); }
        if (n) { vTaskDelay(pdMS_TO_TICKS(500)); }
    } while (n == 64);
}
#endif

#if RO_LOCAL
// Local erase over the raw UART with the coordinator paused. A command loan does not work here: the erase resets the
// chip, the adapter reports the network down and the core re-inits the adapter 2 s later, in the middle of the erase
// (a full erase failed with "radio" at "clear state", the old network stayed). Resume = full re-init by the core.
static int with_paused(int idx, ro_io_fn fn, void *arg, const char **busy)
{
    if (!zb_core_pause(true, 30000))
    {
        zb_core_pause(false, 0); // withdraw: the stack must not stop later with nobody to resume it
        *busy = "coordinator";
        return ZB_NV_ERR_BUSY;
    }
    UartConfig *u = ucfg(idx);
    zb_radio_io_t lines, io;
    zb_ctl_busy(idx, true);
    zb_ctl_io(idx, &lines);
    zb_raw_uart_t raw = {.lines = &lines, .port = idx ? UART_NUM_2 : UART_NUM_1, .tx = u->txPin, .rx = u->rxPin};
    int r = ZB_NV_ERR_IO;
    if (zb_raw_uart_open(&raw, &io, (int)zigbee_effective_baud(zigbee_adapter_for_role(u->uartRole))))
    {
        r = fn(&io, arg);
        zb_raw_uart_close(&raw);
    }
    zb_ctl_busy(idx, false);
    if (r == ZB_NV_OK || r == ZB_NV_ERR_VERIFY) { zb_core_forget_network(); } // before the resume: form a new network
    zb_core_pause(false, 0);
    return r;
}
#endif

#if RO_BACKUP
#define RO_BK_TTL_US (10LL * 60 * 1000000) // an unread backup is dropped after 10 min (the key must not linger in RAM)

static int bk_w(void *ctx, const char *d, size_t n) { return ro_buf_add((ro_buf_t *)ctx, d, n) ? -1 : 0; }

static zb_backup_info_t s_bki;
static int bk_rc; // ZB_BK_ERR_TOO_BIG when the file outgrew RO_BK_MAX (bk_w fails, the component reports "write")

static void bk_opts(zb_backup_opts_t *o)
{
    static char src[40];
    snprintf(src, sizeof(src), "XZG %s", esp_app_get_description()->version);
    o->source = src;
    time_t now = time(NULL);
    o->created = now > 1700000000 ? (uint32_t)now : 0; // no SNTP yet: omit the date
}

static int backup_cmd(zb_radio_proto_t p, const zb_radio_cmd_t *t, void *arg)
{
    (void)arg;
    zb_backup_opts_t o = {0};
    bk_opts(&o);
    return zb_backup_read(p, t, &o, bk_w, &s.bk, on_progress, NULL, &s_bki);
}

static int backup_io(const zb_radio_io_t *io, void *arg)
{
    (void)arg;
    zb_backup_opts_t o = {0};
    bk_opts(&o);
    return zb_backup_read_uart(io, s.proto, &o, bk_w, &s.bk, on_progress, NULL, &s_bki);
}

static int restore_io(const zb_radio_io_t *io, void *arg)
{
    (void)arg;
    ro_rd_t rd = {.b = &s.bk};
    zb_restore_opts_t o = {0};
    return zb_backup_restore_uart(io, s.proto, &o, ro_rd, &rd, ZB_BACKUP_CONFIRM_RESTORE, on_progress, NULL, &s_bki);
}

static const char *bk_err(int r) { return r == ZB_BK_ERR_WRITE ? (s.bk.n + 512 > RO_BK_MAX ? "too_big" : "no_memory") : zb_backup_err_str(r); } // write = our RAM buffer refused
#endif

static void op_task(void *arg)
{
    (void)arg;
    int idx = s.st.uart, r;
    const char *busy = NULL;
    int ie_method = s.ieee.method;
    uint8_t ie_new[8];
    memcpy(ie_new, s.ieee.ieee, 8);
    s_after_ok = false;
#if RO_BACKUP
    if (s.st.op == RO_OP_BACKUP || s.st.op == RO_OP_RESTORE)
    {
        memset(&s_bki, 0, sizeof(s_bki));
        if (s.st.op == RO_OP_BACKUP)
        {
            r = with_cmd(idx, s.mode, s.proto, backup_cmd, NULL, &busy); // read-only: a command loan in local mode
        }
#if RO_LOCAL
        else if (s.mode == RO_MODE_LOCAL)
        {
            // the chip is reset: coordinator paused (no auto re-init), on success it forgets its network data and
            // adopts the restored network from the chip on resume (never forms a new one)
            r = with_paused(idx, restore_io, NULL, &busy);
            if (r == ZB_NV_OK || r == ZB_NV_ERR_VERIFY) { s.st.restart = true; }
        }
#endif
        else { r = with_bridge(idx, restore_io, NULL, &busy); }
        const char *err = r == ZB_NV_OK ? NULL : busy ? "busy" : bk_err(r);
        // only counts, never key material
        ESP_LOGI(TAG, "uart%d %s id %d: %s%s %u devices, %u link keys, %u bytes", idx + 1, ro_op_name(s.st.op), s.st.id, err ? "error " : "ok",
                 err ? err : "", s_bki.devices, s_bki.link_keys, (unsigned)s.bk.n);
        lock();
        if (s.st.op == RO_OP_RESTORE || err) { ro_buf_free(&s.bk); } // the upload is consumed; a failed backup is dropped
        else
        {
            s.bk_id = s.st.id;
            s.bk_t = esp_timer_get_time();
        }
        s.st.state = err ? RO_ERROR : RO_DONE;
        if (err) { strlcpy(s.st.error, err, sizeof(s.st.error)); }
        else { s.st.progress = 100; }
        unlock();
        emit(err ? "error" : "done");
        lock();
        s.active = false;
        unlock();
        vTaskDelete(NULL);
        return;
    }
#endif
    if (s.st.op == RO_OP_ERASE)
    {
        #if RO_LOCAL
        r = s.mode == RO_MODE_LOCAL ? with_paused(idx, erase_io, NULL, &busy) : with_bridge(idx, erase_io, NULL, &busy);
#else
        r = with_bridge(idx, erase_io, NULL, &busy);
#endif
#if RO_LOCAL
        if (s.mode == RO_MODE_LOCAL && (r == ZB_NV_OK || r == ZB_NV_ERR_VERIFY))
        {
            local_after_erase();
            s.st.restart = true;
        }
#endif
    }
#if CONFIG_XZG_ZIGBEE_RADIO_FLASH
    else if (s.ieee.method == RO_M_CCFG) { r = with_bridge(idx, ccfg_io, NULL, &busy); }
#endif
    else if (s.ieee.method == RO_M_CCFG) { r = ZB_NV_ERR_UNSUPPORTED; }
    else { r = with_cmd(idx, s.mode, s.proto, ieee_cmd, NULL, &busy); }
    memset(&s.ieee, 0, sizeof(s.ieee));
    if (r == ZB_NV_OK && s.proto == ZB_RADIO_ZSTACK && (ie_method == RO_M_NV || ie_method == RO_M_CLEAR || (s.st.op == RO_OP_ERASE && s.level == 0)))
    {
        // own override: written (NV / erase + new address) or gone (clear, full erase deletes NV 0x0001)
        iek_load();
        if (ie_method == RO_M_NV) { memcpy(s_iek[idx].own, ie_new, 8); }
        else { memset(s_iek[idx].own, 0, 8); }
        iek_save(idx);
    }
    if (s_after_ok) { radio_info_set_ieee(idx, s_after); } // the cached radio info showed the old address until a reboot
    const char *err = r == ZB_NV_OK ? NULL : busy ? "busy" : zb_nv_err_str(r);
    ESP_LOGI(TAG, "uart%d %s id %d: %s%s%s", idx + 1, ro_op_name(s.st.op), s.st.id, err ? "error " : "ok", err ? err : "", busy ? busy : "");
    lock();
    s.st.state = err ? RO_ERROR : RO_DONE;
    if (err) { strlcpy(s.st.error, err, sizeof(s.st.error)); }
    else { s.st.progress = 100; }
    unlock();
    emit(err ? "error" : "done");
    lock();
    s.active = false;
    unlock();
    vTaskDelete(NULL);
}

// ---------- HTTP ----------

static esp_err_t send_json(httpd_req_t *req, const char *status, const char *body)
{
    if (status) { httpd_resp_set_status(req, status); }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, body);
}

static esp_err_t send_err(httpd_req_t *req, const char *status, const char *err, const char *key, const char *val)
{
    char b[120];
    if (key) { snprintf(b, sizeof(b), "{\"ok\":false,\"error\":\"%s\",\"%s\":\"%s\"}", err, key, val); }
    else { snprintf(b, sizeof(b), "{\"ok\":false,\"error\":\"%s\"}", err); }
    return send_json(req, status, b);
}

static int q_uart(httpd_req_t *req, bool *ccfg)
{
    char q[40] = "", v[8] = "";
    httpd_req_get_url_query_str(req, q, sizeof(q));
    if (ccfg) { *ccfg = httpd_query_key_value(q, "ccfg", v, sizeof(v)) == ESP_OK && !strcmp(v, "1"); }
    if (httpd_query_key_value(q, "uart", v, sizeof(v)) != ESP_OK) { return 0; }
    return (v[0] == '0' || v[0] == '1') && !v[1] ? v[0] - '0' : -1;
}

static bool ccfg_possible(const ro_caps_t *c)
{
#if CONFIG_XZG_ZIGBEE_RADIO_FLASH
    return c->mode == RO_MODE_BRIDGE && c->proto == ZB_RADIO_ZSTACK;
#else
    (void)c;
    return false;
#endif
}

static esp_err_t h_caps(httpd_req_t *req)
{
    int idx = q_uart(req, NULL);
    if (idx < 0) { return send_err(req, "400 Bad Request", "bad_param", "field", "uart"); }
    ro_caps_t c = caps_of(idx);
    bool chip = c.mode != RO_MODE_OFF && (c.proto == ZB_RADIO_ZSTACK || c.proto == ZB_RADIO_EZSP);
    bool bk = chip && RO_BACKUP;
    char busy[16] = "null", b[340];
    if (c.busy) { snprintf(busy, sizeof(busy), "\"%s\"", c.busy); }
    snprintf(b, sizeof(b), "{\"uart\":%d,\"proto\":\"%s\",\"mode\":\"%s\",\"supported\":%s,\"erase\":%s,\"ieee\":{\"read\":%s,\"ccfg\":%s},"
             "\"backup\":%s,\"restore\":%s,\"busy\":%s,\"busyReason\":%s}",
             idx, proto_name(c.proto), c.mode == RO_MODE_LOCAL ? "local" : c.mode == RO_MODE_BRIDGE ? "bridge" : "off", chip ? "true" : "false",
             chip ? "[\"full\",\"quick\"]" : "[]", chip ? "true" : "false", ccfg_possible(&c) ? "true" : "false", bk ? "true" : "false", bk ? "true" : "false",
             c.busy ? "true" : "false", busy);
    return send_json(req, NULL, b);
}

static esp_err_t h_status(httpd_req_t *req)
{
    char b[220];
    lock();
    size_t n = ro_status_fmt(b, sizeof(b), &s.st);
    unlock();
    return n ? send_json(req, NULL, b) : httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "status");
}

// IEEE read runs in the request (a few frames, < 3 s; the CCFG read enters the ROM bootloader, ~2 s)
static zb_ieee_info_t s_info;
static int read_cmd(zb_radio_proto_t p, const zb_radio_cmd_t *t, void *arg)
{
    (void)arg;
    return zb_ieee_read(p, t, &s_info);
}
#if CONFIG_XZG_ZIGBEE_RADIO_FLASH
static uint8_t s_fac[8], s_ccfg[8];
static int ccfg_read_io(const zb_radio_io_t *io, void *arg)
{
    (void)arg;
    int r = zb_ieee_ccfg_read(io, s_fac, s_ccfg);
    zstack_wait_ready(io);
    return r;
}
#endif

static void put_ieee(cJSON *o, const char *k, const uint8_t le[8])
{
    char h[17];
    ro_ieee_fmt(le, h);
    if (ro_ieee_blank(le)) { cJSON_AddNullToObject(o, k); }
    else { cJSON_AddStringToObject(o, k, h); }
}

static esp_err_t h_ieee_get(httpd_req_t *req)
{
    bool ccfg = false;
    int idx = q_uart(req, &ccfg);
    if (idx < 0) { return send_err(req, "400 Bad Request", "bad_param", "field", "uart"); }
    ro_caps_t c = caps_of(idx);
    if (c.mode == RO_MODE_OFF || (c.proto != ZB_RADIO_ZSTACK && c.proto != ZB_RADIO_EZSP))
    {
        return send_err(req, "501 Not Implemented", "unsupported", "reason", c.mode == RO_MODE_OFF ? "off" : "proto");
    }
    if (ccfg && !ccfg_possible(&c)) { return send_err(req, "501 Not Implemented", "unsupported", "reason", "ccfg"); }
    lock();
    bool taken = !c.busy && !s.active;
    if (taken) { s.active = true; } // the slot keeps scan / other ops away while we read
    unlock();
    if (!taken) { return send_err(req, "409 Conflict", "busy", "reason", c.busy ? c.busy : "op"); }
    const char *busy = NULL;
    memset(&s_info, 0, sizeof(s_info));
    int r = with_cmd(idx, c.mode, c.proto, read_cmd, NULL, &busy);
    cJSON *o = cJSON_CreateObject();
#if CONFIG_XZG_ZIGBEE_RADIO_FLASH
    int rc = ZB_NV_OK;
    if (ccfg && r == ZB_NV_OK)
    {
        memset(s_fac, 0, 8);
        memset(s_ccfg, 0, 8);
        rc = with_bridge(idx, ccfg_read_io, NULL, &busy);
        if (rc == ZB_NV_OK)
        {
            iek_load();
            memcpy(s_iek[idx].fac, s_fac, 8);
            memcpy(s_iek[idx].ccfg, s_ccfg, 8);
            iek_save(idx);
            put_ieee(o, "factory", s_fac);
            put_ieee(o, "ccfg", s_ccfg);
        }
        else { cJSON_AddStringToObject(o, "ccfgError", zb_nv_err_str(rc)); }
    }
#endif
    lock();
    s.active = false;
    unlock();
    if (r != ZB_NV_OK)
    {
        cJSON_Delete(o);
        return busy ? send_err(req, "409 Conflict", "busy", "reason", busy)
                    : send_err(req, r == ZB_NV_ERR_UNSUPPORTED ? "501 Not Implemented" : "502 Bad Gateway", zb_nv_err_str(r), NULL, NULL);
    }
    cJSON_AddNumberToObject(o, "uart", idx);
    cJSON_AddStringToObject(o, "proto", proto_name(c.proto));
    put_ieee(o, "active", s_info.active);
    const char *src = zb_ieee_src_str(s_info.source);
    if (c.proto == ZB_RADIO_ZSTACK && s_info.source == ZB_IEEE_SRC_UNKNOWN)
    {
        // TI: NV 0x0001 always holds the address in use; the source needs the factory / CCFG addresses (cached
        // from the last CCFG read) or the override this firmware wrote
        iek_load();
        const ro_iek_t *k = &s_iek[idx];
        const char *t = ro_ti_source(s_info.active, k->fac, k->ccfg, k->own);
        if (t) { src = t; }
    }
    cJSON_AddStringToObject(o, "source", src);
    if (s_info.has_nv) { put_ieee(o, "nv", s_info.nv); }
    if (s_info.has_mfg) { put_ieee(o, "mfg", s_info.mfg); }
    cJSON_AddBoolToObject(o, "canNv", s_info.can_nv);
    cJSON_AddBoolToObject(o, "canMfg", s_info.can_mfg);
    cJSON_AddBoolToObject(o, "mfgUsed", s_info.mfg_used);
    cJSON_AddBoolToObject(o, "canCcfg", ccfg_possible(&c));
    char *j = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    esp_err_t e = j ? send_json(req, NULL, j) : httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
    free(j);
    return e;
}

static cJSON *read_body(httpd_req_t *req)
{
    if (req->content_len > 400) { return NULL; }
    char body[401] = "";
    size_t got = 0;
    while (got < req->content_len)
    {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n <= 0) { return NULL; }
        got += (size_t)n;
    }
    body[got] = 0;
    cJSON *j = cJSON_Parse(body);
    memset(body, 0, sizeof(body));
    if (!cJSON_IsObject(j)) { cJSON_Delete(j); return NULL; }
    return j;
}

static const char *jstr(const cJSON *j, const char *k) { return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j, k)); }

// common start: uart, gates, job slot. Returns 0 and fills idx/c, or sent the error (returns -1)
static int start_gate(httpd_req_t *req, const cJSON *j, int *idx, ro_caps_t *c, esp_err_t *e)
{
    const cJSON *u = cJSON_GetObjectItemCaseSensitive(j, "uart");
    *idx = !u ? 0 : cJSON_IsNumber(u) && (u->valueint == 0 || u->valueint == 1) ? u->valueint : -1;
    if (*idx < 0) { *e = send_err(req, "400 Bad Request", "bad_param", "field", "uart"); return -1; }
    *c = caps_of(*idx);
    if (c->mode == RO_MODE_OFF || (c->proto != ZB_RADIO_ZSTACK && c->proto != ZB_RADIO_EZSP))
    {
        *e = send_err(req, "501 Not Implemented", "unsupported", "reason", c->mode == RO_MODE_OFF ? "off" : "proto");
        return -1;
    }
    if (c->busy) { *e = send_err(req, "409 Conflict", "busy", "reason", c->busy); return -1; }
    return 0;
}

static esp_err_t start_job(httpd_req_t *req, int idx, const ro_caps_t *c, ro_op_t op)
{
    // caller holds the lock and checked !s.active
    s.active = true;
    s.mode = c->mode;
    s.proto = c->proto;
    memset(&s.st, 0, sizeof(s.st));
    if (op != RO_OP_RESTORE) { ro_buf_free(&s.bk); } // a new op drops an unread backup (restore: s.bk is the upload)
    s.bk_id = 0;
    s.st.id = ++s.last_id;
    s.st.uart = idx;
    s.st.op = op;
    s.st.state = RO_RUNNING;
    strlcpy(s.st.step, "start", sizeof(s.st.step));
    int id = s.st.id;
    unlock();
    if (xTaskCreate(op_task, "radioops", op == RO_OP_BACKUP || op == RO_OP_RESTORE ? 8192 : 6144, NULL, 5, NULL) != pdPASS)
    {
        lock();
        s.active = false;
        s.st.state = RO_ERROR;
        strlcpy(s.st.error, "no_memory", sizeof(s.st.error));
        memset(&s.ieee, 0, sizeof(s.ieee));
        ro_buf_free(&s.bk);
        unlock();
        return send_err(req, "500 Internal Server Error", "no_memory", NULL, NULL);
    }
    char o[40];
    snprintf(o, sizeof(o), "{\"ok\":true,\"id\":%d}", id);
    return send_json(req, NULL, o);
}

// POST /api/radioops/erase {"uart":0,"level":"full|quick","confirm":"ERASE","clearDevices":false,"ieee":"<optional, local>"}
static esp_err_t h_erase(httpd_req_t *req)
{
    cJSON *j = read_body(req);
    if (!j) { return send_err(req, "400 Bad Request", "bad_param", "field", "body"); }
    int idx, level = ro_level_parse(jstr(j, "level"));
    const char *cf = jstr(j, "confirm");
    bool ok_cf = cf && !strcmp(cf, "ERASE"), clr = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "clearDevices"));
    // "ieee" (optional, local mode, Z-Stack / EZSP NV override): set right after the erase, see erase_io()
    const char *ie = jstr(j, "ieee");
    uint8_t ieee_le[8];
    bool new_ieee = ie && *ie, bad_ieee = new_ieee && (!ro_ieee_parse(ie, ieee_le) || ro_ieee_blank(ieee_le));
    ro_caps_t c;
    esp_err_t e = ESP_OK;
    int g = start_gate(req, j, &idx, &c, &e);
    cJSON_Delete(j);
    if (g) { return e; }
    if (level < 0) { return send_err(req, "400 Bad Request", "bad_param", "field", "level"); }
    if (bad_ieee) { return send_err(req, "400 Bad Request", "bad_param", "field", "ieee"); }
    if (new_ieee && c.mode != RO_MODE_LOCAL) { return send_err(req, "501 Not Implemented", "unsupported", "reason", "ieee"); }
    if (!ok_cf) { return send_err(req, "428 Precondition Required", "confirm_required", NULL, NULL); }
    lock();
    if (s.active) { unlock(); return send_err(req, "409 Conflict", "busy", "reason", "op"); }
    s.level = level;
    memset(&s.ieee, 0, sizeof(s.ieee));
    if (new_ieee) { s.ieee.method = RO_M_NV; memcpy(s.ieee.ieee, ieee_le, 8); }
    s.clear_devices = clr && c.mode == RO_MODE_LOCAL;
    ESP_LOGI(TAG, "uart%d nv erase %s%s", idx + 1, level ? "quick" : "full", s.clear_devices ? " + device list" : "");
    return start_job(req, idx, &c, RO_OP_ERASE);
}

// POST /api/radioops/ieee {"uart":0,"method":"nv|mfg|ccfg|clear","ieee":"..","confirm":"IEEE","again":"..","confirm2":"PERMANENT|CCFG"}
static esp_err_t h_ieee_post(httpd_req_t *req)
{
    cJSON *j = read_body(req);
    if (!j) { return send_err(req, "400 Bad Request", "bad_param", "field", "body"); }
    ro_ieee_body_t b = {jstr(j, "ieee"), jstr(j, "method"), jstr(j, "confirm"), jstr(j, "again"), jstr(j, "confirm2")};
    ro_ieee_req_t r;
    const char *bad = ro_ieee_check(&b, &r);
    int idx;
    ro_caps_t c;
    esp_err_t e = ESP_OK;
    int g = start_gate(req, j, &idx, &c, &e);
    cJSON_Delete(j);
    if (g) { return e; }
    if (bad && !strncmp(bad, "bad_param:", 10)) { return send_err(req, "400 Bad Request", "bad_param", "field", bad + 10); }
    if (bad) { return send_err(req, "428 Precondition Required", "confirm_required", NULL, NULL); }
    if (r.method == RO_M_CCFG && !ccfg_possible(&c)) { return send_err(req, "501 Not Implemented", "unsupported", "reason", "ccfg"); }
    if (r.method == RO_M_MFG && c.proto != ZB_RADIO_EZSP) { return send_err(req, "501 Not Implemented", "unsupported", "reason", "mfg"); }
    lock();
    if (s.active) { unlock(); return send_err(req, "409 Conflict", "busy", "reason", "op"); }
    s.ieee = r;
    static const char *const M[] = {"", "nv", "mfg", "ccfg", "clear"};
    ESP_LOGI(TAG, "uart%d ieee %s", idx + 1, M[r.method]);
    return start_job(req, idx, &c, RO_OP_IEEE);
}

#if RO_BACKUP
// GET /api/radioops/backup?uart=0 -> {"ok":true,"id":N}; the file is then GET /api/radioops/backup/file?id=N (once)
static esp_err_t h_backup(httpd_req_t *req)
{
    int idx = q_uart(req, NULL);
    if (idx < 0) { return send_err(req, "400 Bad Request", "bad_param", "field", "uart"); }
    cJSON *j = cJSON_CreateObject();
    cJSON_AddNumberToObject(j, "uart", idx);
    ro_caps_t c;
    esp_err_t e = ESP_OK;
    int g = start_gate(req, j, &idx, &c, &e);
    cJSON_Delete(j);
    if (g) { return e; }
    lock();
    if (s.active) { unlock(); return send_err(req, "409 Conflict", "busy", "reason", "op"); }
    ESP_LOGI(TAG, "uart%d backup", idx + 1);
    return start_job(req, idx, &c, RO_OP_BACKUP);
}

static esp_err_t h_backup_file(httpd_req_t *req)
{
    char q[24] = "", v[12] = "";
    httpd_req_get_url_query_str(req, q, sizeof(q));
    int id = httpd_query_key_value(q, "id", v, sizeof(v)) == ESP_OK ? atoi(v) : 0;
    lock();
    if (s.bk_id && esp_timer_get_time() - s.bk_t > RO_BK_TTL_US) { ro_buf_free(&s.bk); s.bk_id = 0; }
    if (!id || id != s.bk_id || !s.bk.d || s.active)
    {
        unlock();
        return send_err(req, "404 Not Found", "expired", NULL, NULL);
    }
    ro_buf_t b = s.bk; // taken over: one download, then wiped
    memset(&s.bk, 0, sizeof(s.bk));
    s.bk_id = 0;
    int uart = s.st.uart;
    unlock();
    char name[64], cd[96];
    ro_bk_name(name, sizeof(name), uart, NULL);
    snprintf(cd, sizeof(cd), "attachment; filename=\"%s\"", name);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Content-Disposition", cd);
    esp_err_t e = ESP_OK;
    for (size_t o = 0; o < b.n && e == ESP_OK; o += 2048) { e = httpd_resp_send_chunk(req, b.d + o, b.n - o > 2048 ? 2048 : b.n - o); }
    if (e == ESP_OK) { e = httpd_resp_send_chunk(req, NULL, 0); }
    ro_buf_free(&b);
    return e;
}

// POST /api/radioops/restore?uart=0&confirm=RESTORE, body = the OCB file (max 64 KB, held in RAM for the job only)
static esp_err_t h_restore(httpd_req_t *req)
{
    char q[48] = "", v[12] = "";
    httpd_req_get_url_query_str(req, q, sizeof(q));
    bool ok_cf = httpd_query_key_value(q, "confirm", v, sizeof(v)) == ESP_OK && !strcmp(v, "RESTORE");
    int idx = q_uart(req, NULL);
    if (idx < 0) { return send_err(req, "400 Bad Request", "bad_param", "field", "uart"); }
    if (!ro_upload_len_ok(req->content_len))
    {
        return req->content_len ? send_err(req, "413 Payload Too Large", "too_big", NULL, NULL) : send_err(req, "400 Bad Request", "bad_param", "field", "body");
    }
    cJSON *j = cJSON_CreateObject();
    cJSON_AddNumberToObject(j, "uart", idx);
    ro_caps_t c;
    esp_err_t e = ESP_OK;
    int g = start_gate(req, j, &idx, &c, &e);
    cJSON_Delete(j);
    if (g) { return e; }
    if (!ok_cf) { return send_err(req, "428 Precondition Required", "confirm_required", NULL, NULL); }
    if (heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < req->content_len + 24 * 1024)
    {
        return send_err(req, "507 Insufficient Storage", "no_memory", NULL, NULL);
    }
    lock();
    if (s.active) { unlock(); return send_err(req, "409 Conflict", "busy", "reason", "op"); }
    s.active = true; // slot taken while the upload arrives
    ro_buf_free(&s.bk);
    s.bk_id = 0;
    unlock();
    ro_buf_t b = {0};
    char *chunk = malloc(1024);
    bool ok = chunk != NULL;
    for (size_t got = 0; ok && got < req->content_len;)
    {
        int n = httpd_req_recv(req, chunk, req->content_len - got > 1024 ? 1024 : req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) { continue; }
        ok = n > 0 && !ro_buf_add(&b, chunk, (size_t)n);
        got += n > 0 ? (size_t)n : 0;
    }
    if (chunk) { memset(chunk, 0, 1024); free(chunk); }
    lock();
    if (!ok)
    {
        ro_buf_free(&b);
        s.active = false;
        unlock();
        return send_err(req, "400 Bad Request", "bad_param", "field", "body");
    }
    s.bk = b;
    ESP_LOGI(TAG, "uart%d restore, %u bytes", idx + 1, (unsigned)b.n);
    return start_job(req, idx, &c, RO_OP_RESTORE); // start_job sets s.active again
}
#endif

esp_err_t radio_ops_register(httpd_handle_t server)
{
    if (!s_mtx && !(s_mtx = xSemaphoreCreateMutex())) { return ESP_ERR_NO_MEM; }
    static const struct
    {
        const char *uri;
        httpd_method_t m;
        esp_err_t (*h)(httpd_req_t *);
    } T[] = {
        {"/api/radioops/caps", HTTP_GET, h_caps},
        {"/api/radioops/status", HTTP_GET, h_status},
        {"/api/radioops/erase", HTTP_POST, h_erase},
        {"/api/radioops/ieee", HTTP_GET, h_ieee_get},
        {"/api/radioops/ieee", HTTP_POST, h_ieee_post},
#if RO_BACKUP
        {"/api/radioops/backup", HTTP_GET, h_backup},
        {"/api/radioops/backup/file", HTTP_GET, h_backup_file},
        {"/api/radioops/restore", HTTP_POST, h_restore},
#endif
    };
    for (size_t i = 0; i < sizeof(T) / sizeof(T[0]); i++)
    {
        httpd_uri_t u = {.uri = T[i].uri, .method = T[i].m, .handler = T[i].h};
        esp_err_t e = access_register(server, &u);
        if (e != ESP_OK) { return e; }
    }
    return ESP_OK;
}
