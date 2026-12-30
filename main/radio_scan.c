// Radio channel energy scan: job, UART gates, HTTP API, SSE (see radio_scan.h, contract: radio-scan PLAN section 4).
#include "radio_scan.h"
#include "radio_scan_logic.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "access.h"
#include "board.h"
#include "config.h"
#include "events.h"
#include "radio_info.h"
#include "radio_ops.h"
#include "uarts.h"
#include "zb_ctl.h"
#include "cJSON.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#if CONFIG_XZG_ZIGBEE_RADIO_FLASH
#include "radio_flash.h"
#endif
#include "zb_scan.h" // xzg_radio_component: all chip logic (also in the minimal build)
#if CONFIG_XZG_ZIGBEE
#include "zb_lend.h" // local coordinator: command-level radio loan
#include "zigbee_glue.h"
#define RS_LOCAL 1
#else
#define RS_LOCAL 0
#endif

static const char *TAG = "radioscan";
extern ThisConfigStruct hwConfig;

#define RS_STATUS_MAX 1200
#define RS_HOLD_MAX_MS 60000 // bridge: longest UART hold per pass
#define RS_TASK_STACK 6144

static SemaphoreHandle_t s_mtx;
// Results reach the SSE through a queue: the callback runs on the adapter rx path (local mode) and must not block on
// sockets. The job task drains the queue and sends; a worker task runs the scan. ch 0 = worker finished.
typedef struct { int8_t ch, dbm, peak, pass, progress; } rs_ev_t;
static QueueHandle_t s_q;
static int s_rc;
static const char *s_busy;
static struct
{
    rs_result_t r;
    bool active;          // job slot taken (start .. task end)
    bool holds;           // bridge UART held
    volatile bool abort;
    rs_mode_t mode;
    uint32_t mask;
    int dur, done, total;
    bool blank;           // Z-Stack bridge: a proven blank chip gets a temporary network (ZB_SCAN_BLANK), confirmed
    int last_id;
} s;

static void lock(void) { xSemaphoreTake(s_mtx, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mtx); }
static UartConfig *ucfg(int idx) { return idx == 0 ? &hwConfig.uart1 : &hwConfig.uart2; }

static rs_proto_t role_proto(uart_role_t r)
{
    return r == UART_ROLE_EZSP ? RS_PROTO_EZSP : r == UART_ROLE_ZSTACK ? RS_PROTO_ZSTACK : r == UART_ROLE_ZBOSS ? RS_PROTO_ZBOSS : RS_PROTO_NONE;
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

typedef struct { rs_gate_t g; rs_mode_t mode; rs_proto_t proto; int channel; } rs_caps_t;

static rs_caps_t caps_of(int idx)
{
    UartConfig *u = ucfg(idx);
    rs_gate_in_t in = {.proto = role_proto(u->uartRole), .mode = RS_MODE_OFF};
    rs_caps_t c = {.channel = 0};
    uart_stats_t st;
    if (uart_cfg_on(u) && uart_mode(u) == PORT_MODE_LOCAL)
    {
#if RS_LOCAL
        if (zigbee_glue_line() == idx + 1)
        {
            zb_lend_info_t li;
            zb_lend_info(&li);
            in.mode = RS_MODE_LOCAL;
            in.net_up = li.net_up;
            in.radio = li.proto != ZB_RADIO_ANY;
            in.proto = li.proto == ZB_RADIO_EZSP ? RS_PROTO_EZSP : li.proto == ZB_RADIO_ZSTACK ? RS_PROTO_ZSTACK
                     : li.proto == ZB_RADIO_ZBOSS ? RS_PROTO_ZBOSS : in.proto;
            c.channel = li.net_up ? li.channel : 0;
        }
#endif
    }
    else if (uart_cfg_on(u) && uarts_stats(idx, &st))
    {
        in.mode = RS_MODE_BRIDGE;
        in.radio = true;
        in.clients = uarts_clients() > 0; // any client blocks the probe gate (uarts_probe_begin)
        in.flash = uarts_flash_mode();
    }
    lock();
    in.scanning = s.active || radio_ops_busy(); // one radio job at a time (radio_ops.c)
    unlock();
    in.flashing = flashing(idx);
    c.mode = in.mode;
    c.proto = in.proto;
    c.g = rs_gate(&in);
    return c;
}

// ---------- SSE ----------

static void emit_ch(int ch, int dbm, int peak, int pass)
{
    char b[96];
    snprintf(b, sizeof(b), "{\"id\":%d,\"t\":\"ch\",\"ch\":%d,\"dbm\":%d,\"peak\":%d,\"pass\":%d}", s.r.id, ch, dbm, peak, pass);
    events_send("radioscan", b);
}

static void emit_t(const char *t, const char *extra)
{
    char b[96];
    snprintf(b, sizeof(b), "{\"id\":%d,\"t\":\"%s\"%s}", s.r.id, t, extra ? extra : "");
    events_send("radioscan", b);
}

static void on_result(uint8_t ch, int8_t dbm, uint8_t raw, void *ctx)
{
    (void)ctx;
    lock();
    bool ok = rs_put(&s.r, ch, dbm, s.r.relative ? raw : -1);
    if (ok && s.done < s.total) { s.done++; }
    s.r.progress = rs_progress(s.done, s.total);
    rs_ev_t e = {.ch = (int8_t)ch, .dbm = dbm, .pass = (int8_t)s.r.pass, .progress = (int8_t)s.r.progress};
    if (ok) { e.peak = s.r.ch[ch - RS_CH_MIN].peak; }
    unlock();
    if (ok && s_q) { xQueueSend(s_q, &e, 0); } // full queue: status polling still has the value
}

static zb_radio_proto_t zproto(rs_proto_t p) { return p == RS_PROTO_EZSP ? ZB_RADIO_EZSP : p == RS_PROTO_ZSTACK ? ZB_RADIO_ZSTACK : ZB_RADIO_ANY; }

// one bridge pass: take the UART (radio_info lock + probe gate), scan through the radio component, release.
static int bridge_pass(int idx, const char **busy)
{
    if (!radio_info_lock(2000)) { *busy = "scan"; return ZB_SCAN_ERR_BUSY; } // radio_info probe running
    if (!uarts_probe_begin(idx))
    {
        radio_info_unlock();
        *busy = uarts_clients() > 0 ? "client" : uarts_flash_mode() ? "flash" : "pipe";
        return ZB_SCAN_ERR_BUSY;
    }
    lock();
    s.holds = true;
    unlock();
    zb_ctl_busy(idx, true); // manual pin forcing refused
    zb_radio_io_t io;
    zb_ctl_io(idx, &io); // probe gate read/write
    int to = zb_scan_timeout_ms(zproto(s.r.proto), s.mask, (uint8_t)s.dur);
    // confirmed at start (428 otherwise): Z-Stack may resume a saved network (fail closed, see zb_scan.h)
    int r = zb_scan_uart(&io, zproto(s.r.proto), s.mask, (uint8_t)s.dur, on_result, NULL, to < RS_HOLD_MAX_MS ? to : RS_HOLD_MAX_MS,
                         &s.abort, ZB_SCAN_RESUME | (s.blank ? ZB_SCAN_BLANK : 0));
    zb_ctl_busy(idx, false);
    uarts_probe_end(idx);
    radio_info_unlock();
    lock();
    s.holds = false;
    unlock();
    return r;
}

#if RS_LOCAL
static int local_pass(void)
{
    zb_radio_cmd_t t;
    int r = zb_lend_begin(&t);
    if (r) { return r == -2 ? ZB_SCAN_ERR_BUSY : ZB_SCAN_ERR_UNSUPPORTED; }
    r = zb_scan_cmd(zproto(s.r.proto), &t, s.mask, (uint8_t)s.dur, on_result, NULL, 0, &s.abort);
    zb_lend_end();
    return r;
}
#endif

static void finish(rs_state_t st, const char *err)
{
    lock();
    s.r.state = st;
    if (err) { strlcpy(s.r.error, err, sizeof(s.r.error)); }
    if (st == RS_DONE) { s.r.progress = 100; }
    unlock();
    if (st == RS_DONE) { emit_t("done", NULL); }
    else if (st == RS_ABORTED) { emit_t("aborted", NULL); }
    else
    {
        char e[48];
        snprintf(e, sizeof(e), ",\"error\":\"%s\"", err ? err : "error");
        emit_t("error", e);
    }
}

static void scan_worker(void *arg)
{
    (void)arg;
    int idx = s.r.uart, rc = 0;
    const char *busy = NULL;
    for (int p = 1; p <= s.r.repeat && !s.abort; p++)
    {
        lock();
        s.r.pass = p;
        s.done = (p - 1) * rs_mask_count(s.mask);
        unlock();
#if RS_LOCAL
        if (s.mode == RS_MODE_LOCAL) { rc = local_pass(); }
        else
#endif
        { rc = bridge_pass(idx, &busy); }
        if (rc != 0) { break; }
        if (p < s.r.repeat) { vTaskDelay(pdMS_TO_TICKS(200)); } // bridge: a waiting TCP client gets the UART in between
    }
    s_rc = rc;
    s_busy = busy;
    rs_ev_t end = {0};
    xQueueSend(s_q, &end, portMAX_DELAY);
    vTaskDelete(NULL);
}

static void scan_task(void *arg)
{
    (void)arg;
    int idx = s.r.uart;
    if (xTaskCreate(scan_worker, "radioscan_w", RS_TASK_STACK, NULL, 5, NULL) != pdPASS)
    {
        s_rc = -1;
        s_busy = NULL;
    }
    else
    {
        rs_ev_t e;
        while (xQueueReceive(s_q, &e, portMAX_DELAY) == pdTRUE && e.ch)
        {
            emit_ch(e.ch, e.dbm, e.peak, e.pass);
            char x[24];
            snprintf(x, sizeof(x), ",\"progress\":%d", e.progress);
            emit_t("progress", x);
        }
    }
    int rc = s_rc;
    const char *busy = s_busy;
    const char *err = rc == 0 ? NULL : busy ? "busy" : zb_scan_err_str(rc);
    bool aborted = s.abort || rc == ZB_SCAN_ERR_ABORTED;
    ESP_LOGI(TAG, "uart%d scan id %d: %s %s%s", idx + 1, s.r.id, aborted ? "aborted" : err ? "error" : "done",
             err && !aborted ? err : "", busy ? busy : "");
    finish(aborted ? RS_ABORTED : err ? RS_ERROR : RS_DONE, aborted ? NULL : err);
    lock();
    s.active = false;
    s.abort = false;
    unlock();
    vTaskDelete(NULL);
}

// ---------- chip LED ----------

static int inj_req(void *c, uint16_t id, const uint8_t *pl, size_t n, uint8_t *rsp, size_t max, int tmo)
{
    int st = uarts_znp_inject((int)(intptr_t)c, (uint8_t)(id >> 8), (uint8_t)id, pl, (uint8_t)n, tmo);
    if (st < 0 || max < 1) { return -1; }
    rsp[0] = (uint8_t)st;
    return 1;
}

static int inj_next(void *c, uint16_t *id, uint8_t *d, size_t max, int tmo)
{
    (void)c, (void)id, (void)d, (void)max;
    vTaskDelay(pdMS_TO_TICKS(tmo));
    return 0;
}

int radio_led(int idx, bool on)
{
    if (idx < 0 || idx > 1) { return -2; }
    UartConfig *u = ucfg(idx);
    zb_radio_cmd_t t;
    int r = -1;
#if RS_LOCAL
    if (uart_mode(u) == PORT_MODE_LOCAL && zigbee_glue_line() == idx + 1)
    {
        zb_lend_info_t li;
        zb_lend_info(&li);
        if (li.proto != ZB_RADIO_ZSTACK) { return -2; }
        if (zb_lend_begin(&t)) { return -1; }
        r = zb_radio_led(ZB_RADIO_ZSTACK, &t, 1, on) ? 0 : -1;
        zb_lend_end();
        return r;
    }
#endif
    uart_stats_t st;
    if (u->uartRole != UART_ROLE_ZSTACK || !uart_cfg_on(u) || !uarts_stats(idx, &st)) { return -2; }
    if (radio_scan_busy(idx) || flashing(idx)) { return -1; }
    if (uarts_clients() > 0) // host connected: inject between its frames
    {
        t = (zb_radio_cmd_t){.request = inj_req, .next = inj_next, .ctx = (void *)(intptr_t)idx};
        return zb_radio_led(ZB_RADIO_ZSTACK, &t, 1, on) ? 0 : -1;
    }
    if (!radio_info_lock(2000)) { return -1; }
    if (uarts_probe_begin(idx))
    {
        zb_radio_io_t io;
        zb_ctl_io(idx, &io);
        zb_radio_znp_cmd(&io, &t);
        r = zb_radio_led(ZB_RADIO_ZSTACK, &t, 1, on) ? 0 : -1;
        uarts_probe_end(idx);
    }
    radio_info_unlock();
    return r;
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

static int q_uart(httpd_req_t *req)
{
    char q[32] = "", v[8] = "";
    httpd_req_get_url_query_str(req, q, sizeof(q));
    if (httpd_query_key_value(q, "uart", v, sizeof(v)) != ESP_OK) { return 0; }
    return (v[0] == '0' || v[0] == '1') && !v[1] ? v[0] - '0' : -1;
}

static esp_err_t h_caps(httpd_req_t *req)
{
    int idx = q_uart(req);
    if (idx < 0) { return send_err(req, "400 Bad Request", "bad_param", "field", "uart"); }
    rs_caps_t c = caps_of(idx);
    int dmax = rs_dur_max(c.proto);
    char reason[24] = "null", busy[16] = "null", ch[8] = "null";
    if (c.g.reason) { snprintf(reason, sizeof(reason), "\"%s\"", c.g.reason); }
    if (c.g.busy) { snprintf(busy, sizeof(busy), "\"%s\"", c.g.busy); }
    if (c.channel) { snprintf(ch, sizeof(ch), "%d", c.channel); }
    char b[320];
    snprintf(b, sizeof(b), "{\"uart\":%d,\"proto\":\"%s\",\"mode\":\"%s\",\"supported\":%s,\"reason\":%s,\"needsConfirm\":%s,"
             "\"duration\":{\"min\":0,\"max\":%d,\"default\":%d},\"busy\":%s,\"busyReason\":%s,\"currentChannel\":%s}",
             idx, rs_proto_name(c.proto), rs_mode_name(c.mode), c.g.supported ? "true" : "false", reason,
             c.g.needs_confirm ? "true" : "false", dmax, rs_dur_default(c.proto), c.g.busy ? "true" : "false", busy, ch);
    return send_json(req, NULL, b);
}

static esp_err_t h_status(httpd_req_t *req)
{
    char *b = malloc(RS_STATUS_MAX);
    if (!b) { return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory"); }
    lock();
    size_t n = rs_status_fmt(b, RS_STATUS_MAX, &s.r);
    unlock();
    esp_err_t r = n ? send_json(req, NULL, b) : httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "status");
    free(b);
    return r;
}

static esp_err_t h_abort(httpd_req_t *req)
{
    lock();
    bool run = s.active;
    if (run) { s.abort = true; }
    rs_mode_t m = s.mode;
    unlock();
    (void)m; // the scan polls s.abort (bridge and local)
    return send_json(req, NULL, "{\"ok\":true}");
}

static void num(const cJSON *o, const char *k, bool *has, double *v)
{
    const cJSON *j = cJSON_GetObjectItemCaseSensitive(o, k);
    if (j) { *has = true; *v = cJSON_IsNumber(j) ? j->valuedouble : 0.5; } // non-number: rejected as non-integer
}

// POST /api/radioscan/start {"uart":0,"mask":134215680,"duration":3,"repeat":1,"confirm":false}
static esp_err_t h_start(httpd_req_t *req)
{
    if (req->content_len > 256) { return send_err(req, "400 Bad Request", "bad_param", "field", "body"); }
    char body[257] = "";
    size_t got = 0;
    while (got < req->content_len)
    {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n <= 0) { return ESP_FAIL; }
        got += (size_t)n;
    }
    body[got] = 0;
    cJSON *j = got ? cJSON_Parse(body) : cJSON_CreateObject();
    if (!cJSON_IsObject(j))
    {
        cJSON_Delete(j);
        return send_err(req, "400 Bad Request", "bad_param", "field", "body");
    }
    rs_body_t b = {0};
    num(j, "uart", &b.has_uart, &b.uart);
    num(j, "mask", &b.has_mask, &b.mask);
    num(j, "duration", &b.has_dur, &b.dur);
    num(j, "repeat", &b.has_rep, &b.rep);
    bool confirm = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "confirm"));
    bool blank = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "blank"));
    cJSON_Delete(j);
    int idx = b.has_uart && (b.uart == 0 || b.uart == 1) ? (int)b.uart : 0;
    rs_caps_t c = caps_of(idx);
    rs_params_t p;
    const char *bad = rs_validate(&b, c.proto, &p);
    if (bad) { return send_err(req, "400 Bad Request", "bad_param", "field", bad); }
    if (!c.g.supported) { return send_err(req, "501 Not Implemented", "unsupported", "reason", c.g.reason); }
    if (c.g.busy) { return send_err(req, "409 Conflict", "busy", "reason", c.g.busy); }
    if (c.g.needs_confirm && !confirm) { return send_err(req, "428 Precondition Required", "confirm_required", NULL, NULL); }
    lock();
    if (s.active)
    {
        unlock();
        return send_err(req, "409 Conflict", "busy", "reason", "scan");
    }
    s.active = true;
    s.abort = false;
    s.mode = c.mode;
    s.mask = p.mask;
    s.dur = p.dur;
    s.blank = blank && confirm && c.mode == RS_MODE_BRIDGE && c.proto == RS_PROTO_ZSTACK;
    s.done = 0;
    s.total = rs_mask_count(p.mask) * p.rep;
    rs_reset(&s.r, ++s.last_id, idx, c.proto, p.rep, c.channel, (long long)time(NULL));
    int id = s.r.id;
    unlock();
    if (xTaskCreate(scan_task, "radioscan", 3072, NULL, 5, NULL) != pdPASS)
    {
        lock();
        s.active = false;
        s.r.state = RS_ERROR;
        strlcpy(s.r.error, "no_memory", sizeof(s.r.error));
        unlock();
        return send_err(req, "500 Internal Server Error", "no_memory", NULL, NULL);
    }
    ESP_LOGI(TAG, "uart%d %s scan id %d mask 0x%08lx dur %d x%d", idx + 1, rs_mode_name(c.mode), id,
             (unsigned long)p.mask, p.dur, p.rep);
    char o[40];
    snprintf(o, sizeof(o), "{\"ok\":true,\"id\":%d}", id);
    return send_json(req, NULL, o);
}

esp_err_t radio_scan_register(httpd_handle_t server)
{
    if (!s_mtx && !(s_mtx = xSemaphoreCreateMutex())) { return ESP_ERR_NO_MEM; }
    if (!s_q && !(s_q = xQueueCreate(20, sizeof(rs_ev_t)))) { return ESP_ERR_NO_MEM; }
    rs_reset(&s.r, 0, 0, RS_PROTO_NONE, 1, 0, 0);
    s.r.state = RS_IDLE;
    s.r.pass = 0;
    static const struct
    {
        const char *uri;
        httpd_method_t m;
        esp_err_t (*h)(httpd_req_t *);
    } T[] = {
        {"/api/radioscan/caps", HTTP_GET, h_caps},
        {"/api/radioscan/status", HTTP_GET, h_status},
        {"/api/radioscan/start", HTTP_POST, h_start},
        {"/api/radioscan/abort", HTTP_POST, h_abort},
    };
    for (size_t i = 0; i < sizeof(T) / sizeof(T[0]); i++)
    {
        httpd_uri_t u = {.uri = T[i].uri, .method = T[i].m, .handler = T[i].h};
        esp_err_t e = access_register(server, &u);
        if (e != ESP_OK) { return e; }
    }
    return ESP_OK;
}

bool radio_scan_busy(int uart_idx)
{
    return s.holds && (uart_idx < 0 || uart_idx == s.r.uart);
}

bool radio_scan_running(void) { return s.active; }
