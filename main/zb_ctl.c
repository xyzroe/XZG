// Radio control lines (RST / BSL) per UART. The PINS come from the UART's own hw config (uartN rstPin/bslPin), the
// SEQUENCES from the UART's ROLE through the component table (zb_radio_seq, xzg_zigbee_coordinator radio part):
//   ZSTACK / EZSP / ZBOSS - reset, bsl, run (+ rejoin for ZSTACK); RAW - none, only manual pin control
//   (zb_ctl_manual_set, MT /sc, /gpio). Identical code path for UART1 and UART2.
// Lines are active low (asserted = 0, idle = 1) unless the board entry says otherwise (uart rstPlr / bslPlr = active level).
#include "zb_ctl.h"
#include "uarts.h"
#include "soc/soc_caps.h"
#include "events.h"
#include "esp_log.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define LINE_RST ZB_RADIO_LINE_RST
#define LINE_BSL ZB_RADIO_LINE_BSL

static const char *s_line_names[2] = {"rst", "bsl"};

typedef struct
{
    gpio_num_t pin;
    uint8_t act; // active level (0 = active low)
    bool forced; // last level was set by hand (cleared by any sequence)
} zb_line_t;

static zb_line_t s_line[ZB_CTL_UARTS][2] = {{{GPIO_NUM_NC, 0, false}, {GPIO_NUM_NC, 0, false}}, {{GPIO_NUM_NC, 0, false}, {GPIO_NUM_NC, 0, false}}};
static uart_role_t s_role[ZB_CTL_UARTS];
static int s_busy[ZB_CTL_UARTS]; // a sequence / BSL session owns the lines

static bool idx_ok(int idx) { return idx >= 0 && idx < ZB_CTL_UARTS; }

static void pin_out(gpio_num_t pin, int act)
{
    if (pin == GPIO_NUM_NC || !GPIO_IS_VALID_OUTPUT_GPIO(pin))
    {
        return;
    }
    gpio_reset_pin(pin);
    gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT); // input buffer on: gpio_get_level reads the real pad level
    gpio_set_level(pin, !act);
}

// ---- every line transition -> RAM ring -> SSE "pins" event (pushed by its own task, sequence timing unaffected) ----
#define TR_RING 32
typedef struct
{
    uint32_t ms;
    uint8_t idx, line, level;
} tr_t;
static tr_t s_tr[TR_RING];
static volatile uint32_t s_tr_head, s_tr_sent; // monotonic counters
static portMUX_TYPE s_tr_mux = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t s_tr_task;

static void tr_record(int idx, int line, int level)
{
    taskENTER_CRITICAL(&s_tr_mux);
    tr_t *t = &s_tr[s_tr_head % TR_RING];
    t->ms = (uint32_t)(esp_timer_get_time() / 1000);
    t->idx = (uint8_t)idx;
    t->line = (uint8_t)line;
    t->level = (uint8_t)level;
    s_tr_head++;
    taskEXIT_CRITICAL(&s_tr_mux);
    if (s_tr_task)
    {
        xTaskNotifyGive(s_tr_task);
    }
}

// data: [[uart, "rst"|"bsl", level, ms], ...] (oldest first)
static void tr_task(void *arg)
{
    char buf[TR_RING * 24 + 4];
    for (;;)
    {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        vTaskDelay(pdMS_TO_TICKS(5)); // batch the steps of one burst
        int n = 0;
        size_t o = 0;
        buf[o++] = '[';
        taskENTER_CRITICAL(&s_tr_mux);
        uint32_t head = s_tr_head;
        if (head - s_tr_sent > TR_RING)
        {
            s_tr_sent = head - TR_RING; // overrun: keep the newest
        }
        tr_t cp[TR_RING];
        for (uint32_t i = s_tr_sent; i != head; i++)
        {
            cp[n++] = s_tr[i % TR_RING];
        }
        s_tr_sent = head;
        taskEXIT_CRITICAL(&s_tr_mux);
        for (int i = 0; i < n; i++)
        {
            o += snprintf(buf + o, sizeof(buf) - o, "%s[%u,\"%s\",%u,%lu]", i ? "," : "", cp[i].idx + 1, s_line_names[cp[i].line & 1],
                          cp[i].level, (unsigned long)cp[i].ms);
        }
        buf[o++] = ']';
        buf[o] = 0;
        if (n && events_clients() > 0)
        {
            events_send("pins", buf);
        }
    }
}

static bool s_usb[ZB_CTL_UARTS];

// USB bridge: the USB-UART chip's RTS/DTR may drive the very same RST/BSL nets (or none) - so the idle level is
// "released with a weak pull" instead of a hard drive; only an active step (web button / sequence) drives the pin.
static void pin_drive(int idx, int line, int level)
{
    gpio_num_t pin = s_line[idx][line].pin;
    if (pin != GPIO_NUM_NC)
    {
        if (s_usb[idx])
        {
            bool idle = level == !s_line[idx][line].act;
            gpio_set_pull_mode(pin, idle ? (level ? GPIO_PULLUP_ONLY : GPIO_PULLDOWN_ONLY) : GPIO_FLOATING);
            gpio_set_direction(pin, idle ? GPIO_MODE_INPUT : GPIO_MODE_INPUT_OUTPUT);
        }
        gpio_set_level(pin, level);
        tr_record(idx, line, level); // driven level (an immediate pad read-back can lag; the 1 s SSE tick reads the pad)
    }
}

static void line_set(int idx, int line, bool asserted)
{
    int act = s_line[idx][line].act;
    pin_drive(idx, line, asserted ? act : !act);
}

void zb_ctl_init(const ThisConfigStruct *hw)
{
    if (!s_tr_task)
    {
        xTaskCreate(tr_task, "zb_pins", 3072, NULL, 4, &s_tr_task);
    }
    const UartConfig *u[ZB_CTL_UARTS] = {&hw->uart1, &hw->uart2};
    for (int i = 0; i < ZB_CTL_UARTS; i++)
    {
        s_role[i] = u[i]->uartRole < UART_ROLE_MAX ? u[i]->uartRole : UART_ROLE_RAW;
        if (i > 0 && (SOC_UART_HP_NUM <= 2 || u[i]->uartLink == OFF))
        {
            continue; // uart2 lines only when that bridge can run (same condition as its /mdns entry)
        }
        gpio_num_t p[2] = {u[i]->rstPin, u[i]->bslPin};
        const uint8_t pl[2] = {u[i]->rstPlr, u[i]->bslPlr};
        for (int l = 0; l < 2; l++)
        {
            s_line[i][l].act = pl[l] ? 1 : 0;
            s_line[i][l].pin = (p[l] != GPIO_NUM_NC && GPIO_IS_VALID_OUTPUT_GPIO(p[l])) ? p[l] : GPIO_NUM_NC;
            pin_out(s_line[i][l].pin, s_line[i][l].act);
        }
        ESP_LOGI("zb_ctl", "uart%d: rst GPIO%d, bsl GPIO%d, role %d", i + 1, s_line[i][LINE_RST].pin,
                 s_line[i][LINE_BSL].pin, s_role[i]);
    }
}

void zb_ctl_set_usb(int idx, bool on)
{
    if (idx_ok(idx))
    {
        s_usb[idx] = on;
        pin_drive(idx, LINE_RST, !s_line[idx][LINE_RST].act); // release now
        pin_drive(idx, LINE_BSL, !s_line[idx][LINE_BSL].act);
    }
}

void zb_ctl_set_role(int idx, uart_role_t role)
{
    if (idx_ok(idx) && role < UART_ROLE_MAX)
    {
        s_role[idx] = role;
    }
}

// A sequence needs every line it touches.
static bool seq_ok(int idx, zb_seq_t a)
{
    if (!idx_ok(idx) || a >= ZB_SEQ_MAX)
    {
        return false;
    }
    unsigned m = zb_radio_seq_lines(zb_ctl_proto(s_role[idx]), a);
    if (!m)
    {
        return false;
    }
    for (int l = 0; l < 2; l++)
    {
        if ((m & (1u << l)) && s_line[idx][l].pin == GPIO_NUM_NC)
        {
            return false;
        }
    }
    return true;
}

bool zb_ctl_has_seq(int idx, zb_seq_t a) { return seq_ok(idx, a); }

bool zb_ctl_run(int idx, zb_seq_t a)
{
    if (!seq_ok(idx, a))
    {
        ESP_LOGW("zb_ctl", "uart%d: no %s seq (role %d)", idx + 1, zb_radio_seq_name(a),
                 idx_ok(idx) ? s_role[idx] : -1);
        return false;
    }
    ESP_LOGW("zb_ctl", "uart%d %s", idx + 1, zb_radio_seq_name(a));
    if (a != ZB_SEQ_BSL)
    {
        uarts_exclusive(false); // reset / run / rejoin leave flash mode
    }
    zb_ctl_busy(idx, true);
    int n = 0;
    const zb_radio_step_t *st = zb_radio_seq(zb_ctl_proto(s_role[idx]), a, &n);
    s_line[idx][LINE_RST].forced = s_line[idx][LINE_BSL].forced = false;
    char tr[96];
    int tl = 0;
    for (int i = 0; i < n; i++)
    {
        line_set(idx, st[i].line, st[i].asserted);
        int rl = 1, bl = 1;
        zb_ctl_level_info(idx, &rl, &bl); // real pad levels after the step
        if (tl < (int)sizeof(tr) - 16)
            tl += snprintf(tr + tl, sizeof(tr) - tl, " R%dB%d/%u", rl, bl, st[i].ms);
        if (st[i].ms)
        {
            vTaskDelay(pdMS_TO_TICKS(st[i].ms));
        }
    }
    zb_ctl_busy(idx, false);
    ESP_LOGI("zb_ctl", "uart%d %s trace:%s", idx + 1, zb_radio_seq_name(a), tl ? tr : "");
    return true;
}

typedef struct
{
    int idx;
    zb_seq_t seq;
} seq_job_t;

static void seq_task(void *arg)
{
    seq_job_t j = *(seq_job_t *)arg;
    free(arg);
    zb_ctl_run(j.idx, j.seq);
    zb_ctl_busy(j.idx, false); // taken by zb_ctl_run_async
    vTaskDelete(NULL);
}

bool zb_ctl_run_async(int idx, zb_seq_t seq)
{
    if (!seq_ok(idx, seq) || zb_ctl_is_busy(idx))
    {
        return false;
    }
    seq_job_t *j = malloc(sizeof(*j));
    if (!j)
    {
        return false;
    }
    j->idx = idx;
    j->seq = seq;
    zb_ctl_busy(idx, true); // 409 for manual forcing / another sequence until the task is done
    if (xTaskCreate(seq_task, "zb_seq", 3072, j, 5, NULL) != pdPASS)
    {
        free(j);
        zb_ctl_busy(idx, false);
        return false;
    }
    return true;
}

void zb_ctl_busy(int idx, bool on)
{
    if (!idx_ok(idx))
    {
        return;
    }
    if (on)
    {
        __atomic_add_fetch(&s_busy[idx], 1, __ATOMIC_SEQ_CST);
    }
    else if (__atomic_sub_fetch(&s_busy[idx], 1, __ATOMIC_SEQ_CST) < 0)
    {
        __atomic_store_n(&s_busy[idx], 0, __ATOMIC_SEQ_CST);
    }
}

bool zb_ctl_is_busy(int idx) { return idx_ok(idx) && s_busy[idx] > 0; }

void zb_reset(void) { zb_ctl_run(0, ZB_SEQ_RESET); }
void zb_enter_bsl(void) { zb_ctl_run(0, ZB_SEQ_BSL); }
void zb_router_rejoin(void) { zb_ctl_run(0, ZB_SEQ_REJOIN); }

bool zb_ctl_can_bsl(int idx) { return seq_ok(idx, ZB_SEQ_BSL) && seq_ok(idx, ZB_SEQ_RUN); }
bool zb_ctl_can_reset(int idx) { return seq_ok(idx, ZB_SEQ_RESET); }

void zb_ctl_pin_info(int idx, int *rst_pin, int *bsl_pin, int *rst_active, int *bsl_active)
{
    gpio_num_t r = idx_ok(idx) ? s_line[idx][LINE_RST].pin : GPIO_NUM_NC;
    gpio_num_t b = idx_ok(idx) ? s_line[idx][LINE_BSL].pin : GPIO_NUM_NC;
    if (rst_pin) { *rst_pin = r == GPIO_NUM_NC ? -1 : r; }
    if (bsl_pin) { *bsl_pin = b == GPIO_NUM_NC ? -1 : b; }
    if (rst_active) { *rst_active = idx_ok(idx) ? s_line[idx][LINE_RST].act : 0; }
    if (bsl_active) { *bsl_active = idx_ok(idx) ? s_line[idx][LINE_BSL].act : 0; }
}

// MT bridge (/sc, /gpio): logical levels, 1 = asserted. Works in every role (manual line control).
void zb_ctl_set_lines(int idx, int has_rst, int rst_lvl, int has_bsl, int bsl_lvl)
{
    if (!idx_ok(idx))
    {
        return;
    }
    // BSL must be asserted BEFORE reset is released (the chip samples it at start-up); otherwise reset first.
    bool bsl_first = has_bsl && bsl_lvl && has_rst && !rst_lvl;
    for (int pass = 0; pass < 2; pass++)
    {
        bool do_bsl = (pass == 0) == bsl_first;
        if (do_bsl && has_bsl) { line_set(idx, LINE_BSL, bsl_lvl); }
        if (!do_bsl && has_rst) { line_set(idx, LINE_RST, rst_lvl); }
    }
    int rl = 1, bl = 1;
    zb_ctl_level_info(idx, &rl, &bl);
    ESP_LOGI("zb_ctl", "uart%d lines rst=%c bsl=%c -> GPIO%d=%d GPIO%d=%d", idx + 1, has_rst ? '0' + rst_lvl : '-',
             has_bsl ? '0' + bsl_lvl : '-', s_line[idx][LINE_RST].pin, rl, s_line[idx][LINE_BSL].pin, bl);
}

// Real pad levels (pins are INPUT_OUTPUT); 1 when not connected.
void zb_ctl_level_info(int idx, int *rst_lvl, int *bsl_lvl)
{
    gpio_num_t r = idx_ok(idx) ? s_line[idx][LINE_RST].pin : GPIO_NUM_NC;
    gpio_num_t b = idx_ok(idx) ? s_line[idx][LINE_BSL].pin : GPIO_NUM_NC;
    if (rst_lvl) { *rst_lvl = r == GPIO_NUM_NC ? 1 : gpio_get_level(r); }
    if (bsl_lvl) { *bsl_lvl = b == GPIO_NUM_NC ? 1 : gpio_get_level(b); }
}

int zb_ctl_manual_set(int idx, const char *name, int level)
{
    if (!idx_ok(idx) || !name || (level != 0 && level != 1))
    {
        return -1;
    }
    int line = strcmp(name, s_line_names[LINE_RST]) == 0 ? LINE_RST : strcmp(name, s_line_names[LINE_BSL]) == 0 ? LINE_BSL : -1;
    if (line < 0 || s_line[idx][line].pin == GPIO_NUM_NC)
    {
        return -1; // only the configured rst/bsl pins of this UART, never an arbitrary GPIO
    }
    if (zb_ctl_is_busy(idx) || uarts_flash_mode())
    {
        return -2;
    }
    pin_drive(idx, line, level);
    s_line[idx][line].forced = level == s_line[idx][line].act; // differs from idle
    ESP_LOGW("zb_ctl", "uart%d manual %s GPIO%d=%d", idx + 1, name, s_line[idx][line].pin, level);
    return 0;
}

cJSON *zb_ctl_pin_json(int idx)
{
    cJSON *o = cJSON_CreateObject();
    if (!o || !idx_ok(idx))
    {
        return o;
    }
    cJSON_AddNumberToObject(o, "uart", idx + 1);
    cJSON_AddBoolToObject(o, "busy", zb_ctl_is_busy(idx) || uarts_flash_mode());
    for (int l = 0; l < 2; l++)
    {
        gpio_num_t p = s_line[idx][l].pin;
        if (p == GPIO_NUM_NC)
        {
            continue;
        }
        cJSON *j = cJSON_AddObjectToObject(o, s_line_names[l]);
        cJSON_AddNumberToObject(j, "pin", p);
        cJSON_AddNumberToObject(j, "level", gpio_get_level(p));
        cJSON_AddNumberToObject(j, "active", s_line[idx][l].act);
        cJSON_AddBoolToObject(j, "forced", s_line[idx][l].forced);
    }
    return o;
}

zb_radio_proto_t zb_ctl_proto(uart_role_t r)
{
    return r == UART_ROLE_ZSTACK ? ZB_RADIO_ZSTACK : r == UART_ROLE_EZSP ? ZB_RADIO_EZSP : r == UART_ROLE_ZBOSS ? ZB_RADIO_ZBOSS : ZB_RADIO_ANY;
}

// ---- zb_radio_io_t host side over a bridged UART (ctx = idx) ----
static int io_write(void *ctx, const uint8_t *d, size_t n) { return uarts_probe_write((int)(intptr_t)ctx, d, n); }
static int io_read(void *ctx, uint8_t *d, size_t max, int timeout_ms) { return uarts_probe_read((int)(intptr_t)ctx, d, max, timeout_ms); }
static bool io_baud(void *ctx, int baud) { return uarts_set_baud((int)(intptr_t)ctx, baud); }
static void io_log(void *ctx, const char *msg) { ESP_LOGI("zb_radio", "uart%d %s", (int)(intptr_t)ctx + 1, msg); }
static bool io_line(void *ctx, zb_radio_line_t line, int state)
{
    int idx = (int)(intptr_t)ctx;
    if (!idx_ok(idx) || line > LINE_BSL || s_line[idx][line].pin == GPIO_NUM_NC)
    {
        return false;
    }
    s_line[idx][line].forced = false;
    line_set(idx, line, state == ZB_RADIO_ASSERT); // RELEASE = idle (USB bridge: pin_drive releases idle lines itself)
    return true;
}

void zb_ctl_io(int idx, zb_radio_io_t *io)
{
    *io = (zb_radio_io_t){.write = io_write, .read = io_read, .line = io_line, .set_baud = io_baud, .log = io_log, .ctx = (void *)(intptr_t)idx};
}
