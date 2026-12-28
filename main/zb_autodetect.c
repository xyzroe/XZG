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

typedef zb_raw_uart_t det_ctx_t;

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
        uart_driver_delete(d->port);
    d->open = false;
}

static bool io_set_baud(void *ctx, int baud)
{
    det_ctx_t *d = ctx;
    io_close(d);
    const uart_config_t cfg = {.baud_rate = baud, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                               .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
    if (uart_driver_install(d->port, 512, 0, 0, NULL, 0) != ESP_OK)
        return false;
    if (uart_param_config(d->port, &cfg) != ESP_OK ||
        uart_set_pin(d->port, d->tx, d->rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK)
    {
        uart_driver_delete(d->port);
        return false;
    }
    d->open = true;
    return true;
}

static int io_write(void *ctx, const uint8_t *b, size_t n)
{
    det_ctx_t *d = ctx;
    return d->open ? uart_write_bytes(d->port, b, n) : -1;
}

static int io_read(void *ctx, uint8_t *b, size_t max, int timeout_ms)
{
    det_ctx_t *d = ctx;
    return d->open ? uart_read_bytes(d->port, b, max, pdMS_TO_TICKS(timeout_ms)) : -1;
}

static bool io_line(void *ctx, zb_radio_line_t line, int state)
{
    const det_ctx_t *d = ctx;
    if (d->lines)
        return d->lines->line(d->lines->ctx, line, state);
    const zb_detect_cfg_t *c = d->c;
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

bool zb_raw_uart_open(zb_raw_uart_t *d, zb_radio_io_t *io, int baud)
{
    *io = (zb_radio_io_t){.write = io_write, .read = io_read, .line = io_line, .set_baud = io_set_baud, .log = io_log, .ctx = d};
    return io_set_baud(d, baud);
}

void zb_raw_uart_close(zb_raw_uart_t *d) { io_close(d); }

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
    det_ctx_t d = {.c = c, .port = PROBE_UART, .tx = c->tx, .rx = c->rx};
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

int zb_autodetect_ezsp_baud(int port, int tx, int rx, int first)
{
    det_ctx_t d = {.port = port, .tx = tx, .rx = rx};
    const zb_radio_io_t io = {.write = io_write, .read = io_read, .set_baud = io_set_baud, .log = io_log, .ctx = &d};
    const int bauds[] = {first, 115200, 460800, 921600, 230400};
    int got = 0;
    for (int round = 0; round < 2 && !got; round++) // the NCP may still be booting together with the ESP32
        for (size_t i = 0; i < sizeof(bauds) / sizeof(bauds[0]) && !got; i++)
            if (bauds[i] > 0 && (!i || bauds[i] != first) && io_set_baud(&d, bauds[i]) && zb_radio_ezsp_ping(&io, 2000))
                got = bauds[i];
    io_close(&d);
    ESP_LOGI(TAG, "uart%d: EZSP baud %d", port, got);
    return got;
}

bool zb_autodetect_identify(int port, int tx, int rx, int baud, uart_role_t role, const zb_radio_io_t *lines,
                            zb_radio_info_t *out)
{
    det_ctx_t d = {.lines = lines && lines->line ? lines : NULL, .port = port, .tx = tx, .rx = rx};
    const zb_radio_io_t io = {.write = io_write, .read = io_read, .line = d.lines ? io_line : NULL, .set_baud = io_set_baud,
                              .log = io_log, .ctx = &d};
    char chip[40] = "";
    uint8_t ie[8] = {0};
    bool ok = io_set_baud(&d, baud);
    // ROM loader first: it does not need the application (which may still be booting together with the ESP32)
    if (ok && d.lines)
    {
        if (role == UART_ROLE_ZSTACK)
            zb_radio_ti_identify(&io, chip, sizeof(chip), ie);
        else if (role == UART_ROLE_ZBOSS)
            zb_radio_esp_identify(&io, chip, sizeof(chip), baud);
    }
    bool got = false;
    for (int i = 0; ok && !got && i < 8; i++) // application up: ~1-2 s after the reset / "run"
    {
        vTaskDelay(pdMS_TO_TICKS(i ? 1000 : 300));
        got = zb_radio_probe(&io, to_proto(role), false, out);
    }
    ok = got;
    if (chip[0])
        snprintf(out->chip, sizeof(out->chip), "%s", chip);
    if (!out->ieee[0] && !out->ieee[7])
        memcpy(out->ieee, ie, 8);
    io_close(&d);
    ESP_LOGI(TAG, "identify uart%d role %d: %s chip=%s fw=%s", port, role, ok ? "ok" : "no answer", out->chip, out->fw);
    return ok;
}
