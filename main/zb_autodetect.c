#include "zb_autodetect.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

#define TAG "zb_detect"
#define PROBE_UART UART_NUM_1

static bool probe_open(int tx, int rx, int baud)
{
    const uart_config_t cfg = {.baud_rate = baud, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                               .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
                               .source_clk = UART_SCLK_DEFAULT};
    if (tx < 0 || rx < 0) // board without a radio UART (e.g. T-ETH-Lite): never fall back to the default UART1 pins
    {
        return false;
    }
    if (uart_driver_install(PROBE_UART, 512, 0, 0, NULL, 0) != ESP_OK)
    {
        return false;
    }
    if (uart_param_config(PROBE_UART, &cfg) != ESP_OK ||
        uart_set_pin(PROBE_UART, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK)
    {
        uart_driver_delete(PROBE_UART);
        return false;
    }
    return true;
}

// Collects bytes for up to timeout_ms; returns the count.
static int collect(uint8_t *buf, int max, int timeout_ms)
{
    int n = 0;
    int64_t dl = esp_timer_get_time() / 1000 + timeout_ms;
    while (n < max && esp_timer_get_time() / 1000 < dl)
    {
        int r = uart_read_bytes(PROBE_UART, buf + n, max - n, pdMS_TO_TICKS(30));
        if (r > 0)
        {
            n += r;
        }
    }
    return n;
}

static bool znp_alive(void)
{
    static const uint8_t ping[5] = {0xFE, 0x00, 0x21, 0x01, 0x20}; // SYS_PING, FCS = 00^21^01
    uint8_t b[64];
    for (int attempt = 0; attempt < 2; attempt++)
    {
        uart_flush_input(PROBE_UART);
        uart_write_bytes(PROBE_UART, ping, sizeof(ping));
        int n = collect(b, sizeof(b), 400);
        for (int i = 0; i + 3 < n; i++)
        {
            if (b[i] == 0xFE && b[i + 2] == 0x61 && b[i + 3] == 0x01) // SRSP SYS_PING
            {
                return true;
            }
        }
    }
    return false;
}

typedef enum { PR_NONE, PR_ZNP, PR_EZSP, PR_BL } pr_t;

// Gecko bootloader banner "Gecko Bootloader v2.04.02 ... BL >" in b[0..n).
static bool bl_menu(const uint8_t *b, int n, char *ver, size_t vs)
{
    static const char key[] = "Bootloader v";
    for (int i = 0; i + (int)sizeof(key) < n; i++)
    {
        if (memcmp(b + i, key, sizeof(key) - 1) == 0)
        {
            int j = i + sizeof(key) - 1, k = 0;
            while (j < n && k < (int)vs - 1 && ((b[j] >= '0' && b[j] <= '9') || b[j] == '.'))
            {
                ver[k++] = (char)b[j++];
            }
            ver[k] = 0;
            return true;
        }
    }
    return false;
}

// ASH RST: RSTACK (C1 02) or ERROR (C2 02) = NCP; the bootloader menu = a Silabs chip without a running application.
// The NCP answers a RST only after its own restart (about 1.2 s, measured on EFR32MG24 + EmberZNet 9.1), so the window is
// long; it ends early as soon as the answer is complete. The bootloader menu answers within a few ms.
static pr_t ash_probe(char *blver, size_t vs)
{
    static const uint8_t rst[] = {0x1A, 0xC0, 0x38, 0xBC, 0x7E}; // CANCEL, RST, CRC, FLAG
    uint8_t b[160];
    int n = 0;
    uart_flush_input(PROBE_UART);
    uart_write_bytes(PROBE_UART, rst, sizeof(rst));
    int64_t dl = esp_timer_get_time() / 1000 + 1900;
    while (n < (int)sizeof(b) && esp_timer_get_time() / 1000 < dl)
    {
        int r = uart_read_bytes(PROBE_UART, b + n, sizeof(b) - n, pdMS_TO_TICKS(30));
        if (r > 0)
        {
            n += r;
        }
        for (int i = 0; i + 1 < n; i++)
        {
            if ((b[i] == 0xC1 || b[i] == 0xC2) && b[i + 1] == 0x02)
            {
                return PR_EZSP;
            }
        }
        if (bl_menu(b, n, blver, vs) && n > 0 && memchr(b, '>', n))
        {
            return PR_BL; // banner + "BL >" prompt
        }
    }
    return bl_menu(b, n, blver, vs) ? PR_BL : PR_NONE;
}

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

static void idle_pin(int pin, bool hold)
{
    (void)hold; // release only: the caller drives lines with drive_pin
    if (pin >= 0 && GPIO_IS_VALID_OUTPUT_GPIO(pin))
        gpio_reset_pin(pin);
}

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

static void reset_pulse(const zb_detect_cfg_t *c, int bslLevel)
{
    if (c->bsl >= 0)
        drive_pin(c->bsl, bslLevel);
    if (drive_pin(c->rst, c->rstAct))
    {
        vTaskDelay(pdMS_TO_TICKS(100));
        gpio_set_level(c->rst, !c->rstAct);
    }
    vTaskDelay(pdMS_TO_TICKS(c->bsl >= 0 && bslLevel == c->bslAct ? 1300 : 1500)); // BSL stays held while the radio boots (~1.2 s)
}

static void add_baud(int *l, int *n, int b)
{
    for (int i = 0; i < *n; i++)
        if (l[i] == b)
            return;
    l[(*n)++] = b;
}

// One pass over every (protocol, baud) pair. Returns what answered; out->baud / blVer filled.
static pr_t scan_app(const zb_detect_cfg_t *c, zb_detect_t *out)
{
    int bauds[8], nb = 0;
    if (c->prefBaud > 0)
        add_baud(bauds, &nb, c->prefBaud);
    static const int usual[] = {115200, 460800, 921600, 230400, 57600};
    for (unsigned i = 0; i < sizeof(usual) / sizeof(usual[0]); i++)
        add_baud(bauds, &nb, usual[i]);
    for (int i = 0; i < nb; i++)
    {
        int baud = bauds[i];
        bool znp = c->want != UART_ROLE_EZSP && baud == 115200;
        bool ezsp = c->want != UART_ROLE_ZSTACK;
        if (!znp && !ezsp)
            continue;
        if (!probe_open(c->tx, c->rx, baud))
            return PR_NONE;
        pr_t r = PR_NONE;
        if (znp && znp_alive())
            r = PR_ZNP;
        else if (ezsp)
            r = ash_probe(out->blVer, sizeof(out->blVer));
        uart_driver_delete(PROBE_UART);
        if (r != PR_NONE)
        {
            out->baud = baud;
            ESP_LOGI(TAG, "  %s at %d%s%s", r == PR_ZNP ? "ZNP" : r == PR_EZSP ? "EZSP" : "Gecko bootloader", baud,
                     r == PR_BL ? " v" : "", r == PR_BL ? out->blVer : "");
            return r;
        }
    }
    return PR_NONE;
}

void zb_autodetect(const zb_detect_cfg_t *c, zb_detect_t *out)
{
    memset(out, 0, sizeof(*out));
    out->role = UART_ROLE_RAW;
    out->bslAct = c->bslAct;
    // BSL idle BEFORE reset is released: a TI chip leaving reset with BSL low stays in its ROM loader
    if (c->bsl >= 0)
        drive_pin(c->bsl, !c->bslAct);
    if (c->rst >= 0)
        drive_pin(c->rst, !c->rstAct);
    vTaskDelay(pdMS_TO_TICKS(1200)); // radio application boot
    pr_t r = scan_app(c, out);
    if (r == PR_NONE && c->rst >= 0 && c->mayReset)
    {
        ESP_LOGI(TAG, "  no answer, reset pulse");
        reset_pulse(c, !c->bslAct);
        r = scan_app(c, out);
    }
    if (r == PR_BL)
    {
        out->bootSeen = true;
        // The menu is up with BSL at its "idle" level: either there is no application image, or this board's BSL is
        // inverted. Reset with BSL at the other level: an answering application proves the polarity.
        zb_detect_t t = *out;
        if (c->bsl >= 0 && c->rst >= 0 && c->mayReset)
        {
            ESP_LOGI(TAG, "  bootloader at bsl=%d, trying bsl=%d", !c->bslAct, c->bslAct);
            reset_pulse(c, c->bslAct);
            pr_t r2 = scan_app(c, &t);
            if (r2 == PR_EZSP || r2 == PR_ZNP)
            {
                r = r2;
                out->baud = t.baud;
                out->bslAct = !c->bslAct; // asserted (= enters the bootloader) is the level the board idles at by default
                ESP_LOGW(TAG, "  bsl polarity inverted on this board (bslPlr %d)", out->bslAct);
            }
            else if (r2 == PR_BL)
            {
                snprintf(out->blVer, sizeof(out->blVer), "%s", t.blVer);
            }
        }
    }
    if (r == PR_BL)
    {
        out->role = UART_ROLE_EZSP;
        out->bootOnly = true;
        out->baud = 115200;
    }
    else if (r == PR_ZNP || r == PR_EZSP)
    {
        out->role = r == PR_ZNP ? UART_ROLE_ZSTACK : UART_ROLE_EZSP;
    }
    else if (c->want != UART_ROLE_ZSTACK && c->bsl >= 0 && c->rst >= 0 && c->mayReset)
    {
        // Application silent at every baud: ask the bootloader (BSL asserted during reset, XZG-MT enterBootloader).
        ESP_LOGI(TAG, "  entering the bootloader (bsl=%d)", c->bslAct);
        reset_pulse(c, c->bslAct);
        if (probe_open(c->tx, c->rx, 115200))
        {
            uint8_t b[160];
            int n = collect(b, sizeof(b), 600);
            if (n == 0 || !bl_menu(b, n, out->blVer, sizeof(out->blVer)))
            {
                static const uint8_t cr[] = {'\r'};
                uart_write_bytes(PROBE_UART, cr, 1);
                n = collect(b, sizeof(b), 600);
            }
            if (bl_menu(b, n, out->blVer, sizeof(out->blVer)))
            {
                out->bootSeen = out->bootOnly = true;
                out->role = UART_ROLE_EZSP;
                out->baud = 115200;
            }
            uart_driver_delete(PROBE_UART);
        }
        if (!out->bootOnly)
        {
            reset_pulse(c, !c->bslAct); // back to the application
        }
    }
    idle_pin(c->rst, false);
    idle_pin(c->bsl, false);
    ESP_LOGI(TAG, "tx %d rx %d rst %d bsl %d -> role %d baud %d%s%s%s", c->tx, c->rx, c->rst, c->bsl, out->role, out->baud,
             out->bootOnly ? " bootloader-only v" : "", out->bootOnly ? out->blVer : "",
             out->bslAct != c->bslAct ? " (bsl inverted)" : "");
}
