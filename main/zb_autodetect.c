// Zigbee radio autodetect on a board candidate's raw UART pins (boot, before the bridges start): thin host side of
// the component's zb_radio_detect() (include/zb_radio.h) - UART driver + plain GPIO lines through zb_radio_io_t.
#include "zb_autodetect.h"
#include "zb_radio.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

#define TAG "zb_detect"
#define PROBE_UART UART_NUM_1

typedef struct
{
    const zb_detect_cfg_t *c;
    bool open;
} det_ctx_t;

// Plain GPIO output at `level` (a pin left on a peripheral, e.g. ETH, would ignore set_level).
static bool drive_pin(int pin, int level)
{
    if (pin < 0 || !GPIO_IS_VALID_OUTPUT_GPIO(pin))
        return false;
    gpio_reset_pin(pin);
    gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT);
    gpio_set_level(pin, level);
    return true;
}

static void io_close(det_ctx_t *d)
{
    if (d->open)
        uart_driver_delete(PROBE_UART);
    d->open = false;
}

static bool io_set_baud(void *ctx, int baud)
{
    det_ctx_t *d = ctx;
    io_close(d);
    const uart_config_t cfg = {.baud_rate = baud, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                               .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
    if (uart_driver_install(PROBE_UART, 512, 0, 0, NULL, 0) != ESP_OK)
        return false;
    if (uart_param_config(PROBE_UART, &cfg) != ESP_OK ||
        uart_set_pin(PROBE_UART, d->c->tx, d->c->rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK)
    {
        uart_driver_delete(PROBE_UART);
        return false;
    }
    d->open = true;
    return true;
}

static int io_write(void *ctx, const uint8_t *b, size_t n)
{
    return ((det_ctx_t *)ctx)->open ? uart_write_bytes(PROBE_UART, b, n) : -1;
}

static int io_read(void *ctx, uint8_t *b, size_t max, int timeout_ms)
{
    if (!((det_ctx_t *)ctx)->open)
        return -1;
    return uart_read_bytes(PROBE_UART, b, max, pdMS_TO_TICKS(timeout_ms));
}

static bool io_line(void *ctx, zb_radio_line_t line, int state)
{
    const zb_detect_cfg_t *c = ((det_ctx_t *)ctx)->c;
    int pin = line == ZB_RADIO_LINE_RST ? c->rst : c->bsl;
    int act = line == ZB_RADIO_LINE_RST ? c->rstAct : c->bslAct;
    if (pin < 0 || !GPIO_IS_VALID_OUTPUT_GPIO(pin))
        return false;
    if (state == ZB_RADIO_RELEASE)
        gpio_reset_pin(pin);
    else
        drive_pin(pin, state == ZB_RADIO_ASSERT ? act : !act);
    return true;
}

static void io_log(void *ctx, const char *msg) { ESP_LOGI(TAG, "  %s", msg); }

void zb_autodetect_restore(int rst, int rstAct, int bsl, int bslAct)
{
    // Probes of other candidates can pulse RST via a foreign TX pin with BSL floating: a TI chip then stays in its ROM loader.
    drive_pin(bsl, !bslAct);
    if (drive_pin(rst, rstAct))
    {
        vTaskDelay(pdMS_TO_TICKS(100));
        gpio_set_level(rst, !rstAct);
    }
    vTaskDelay(pdMS_TO_TICKS(1500)); // application boot; lines stay idle until zb_ctl_init takes over
}

static zb_radio_proto_t to_proto(uart_role_t r)
{
    return r == UART_ROLE_ZSTACK ? ZB_RADIO_ZSTACK : r == UART_ROLE_EZSP ? ZB_RADIO_EZSP : r == UART_ROLE_ZBOSS ? ZB_RADIO_ZBOSS : ZB_RADIO_ANY;
}

void zb_autodetect(const zb_detect_cfg_t *c, zb_detect_t *out)
{
    memset(out, 0, sizeof(*out));
    out->role = UART_ROLE_RAW;
    out->bslAct = c->bslAct;
    det_ctx_t d = {.c = c};
    const zb_radio_io_t io = {.write = io_write, .read = io_read, .line = io_line, .set_baud = io_set_baud, .log = io_log, .ctx = &d};
    const zb_radio_detect_cfg_t dc = {.want = to_proto(c->want), .pref_baud = c->prefBaud, .may_reset = c->mayReset && c->rst >= 0};
    zb_radio_detect_t r;
    zb_radio_detect(&io, &dc, &r);
    io_close(&d);
    out->role = r.proto == ZB_RADIO_ZSTACK ? UART_ROLE_ZSTACK : r.proto == ZB_RADIO_EZSP ? UART_ROLE_EZSP : r.proto == ZB_RADIO_ZBOSS ? UART_ROLE_ZBOSS : UART_ROLE_RAW;
    out->baud = r.baud;
    out->bootOnly = r.boot_only;
    out->bootSeen = r.boot_seen;
    out->bslAct = r.bsl_inverted ? !c->bslAct : c->bslAct;
    snprintf(out->blVer, sizeof(out->blVer), "%s", r.bl_ver);
    ESP_LOGI(TAG, "tx %d rx %d rst %d bsl %d -> role %d baud %d%s%s%s", c->tx, c->rx, c->rst, c->bsl, out->role, out->baud,
             out->bootOnly ? " bootloader-only v" : "", out->bootOnly ? out->blVer : "", r.bsl_inverted ? " (bsl inverted)" : "");
}
