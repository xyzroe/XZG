#include "zb_autodetect.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

#define TAG "zb_detect"
#define PROBE_UART UART_NUM_1

static bool probe_open(int tx, int rx, int baud)
{
    const uart_config_t cfg = {.baud_rate = baud, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                               .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
                               .source_clk = UART_SCLK_DEFAULT};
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

static bool ezsp_alive(void)
{
    static const uint8_t rst[] = {0x1A, 0xC0, 0x38, 0xBC, 0x7E}; // CANCEL, RST, CRC, FLAG
    uint8_t b[64];
    for (int attempt = 0; attempt < 2; attempt++)
    {
        uart_flush_input(PROBE_UART);
        uart_write_bytes(PROBE_UART, rst, sizeof(rst));
        int n = collect(b, sizeof(b), 700);
        for (int i = 0; i + 5 < n; i++)
        {
            if (b[i] == 0xC1 && b[i + 1] == 0x02) // RSTACK, ASH v2
            {
                return true;
            }
        }
    }
    return false;
}

static void idle_pin(int pin, bool hold)
{
    if (pin < 0 || !GPIO_IS_VALID_OUTPUT_GPIO(pin))
        return;
    if (hold)
    {
        gpio_reset_pin(pin); // plain GPIO function: a pin left on a peripheral (ETH) would ignore set_level
        gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT);
        gpio_set_level(pin, 1);
    }
    else
    {
        gpio_reset_pin(pin);
    }
}

void zb_autodetect_restore(int rst, int bsl)
{
    // The probes of the other candidates can have pulsed this board's RST through a foreign UART TX pin with BSL
    // floating, which leaves a TI chip in its ROM loader (silent until the next reset).
    if (bsl >= 0 && GPIO_IS_VALID_OUTPUT_GPIO(bsl))
    {
        gpio_reset_pin(bsl);
        gpio_set_direction(bsl, GPIO_MODE_INPUT_OUTPUT);
        gpio_set_level(bsl, 1);
    }
    if (rst >= 0 && GPIO_IS_VALID_OUTPUT_GPIO(rst))
    {
        gpio_reset_pin(rst);
        gpio_set_direction(rst, GPIO_MODE_INPUT_OUTPUT);
        gpio_set_level(rst, 0);
        vTaskDelay(pdMS_TO_TICKS(100));
        gpio_set_level(rst, 1);
    }
    vTaskDelay(pdMS_TO_TICKS(1500)); // application boot; the lines stay driven idle until zb_ctl_init takes over
}

uart_role_t zb_autodetect_role(int tx, int rx, int rst, int bsl, uart_role_t want)
{
    uart_role_t role = UART_ROLE_RAW;
    idle_pin(bsl, true); // BSL idle BEFORE reset is released: a TI chip leaving reset with BSL low stays in its ROM loader
    idle_pin(rst, true);
    vTaskDelay(pdMS_TO_TICKS(1200)); // radio application boot
    static const int bauds[] = {115200, 460800};
    for (int pass = 0; pass < 1 && role == UART_ROLE_RAW; pass++)
    {
        for (int i = 0; i < (want == UART_ROLE_ZSTACK ? 1 : 2) && role == UART_ROLE_RAW; i++)
        {
        if (!probe_open(tx, rx, bauds[i]))
        {
            break;
        }
        if (i == 0 && want != UART_ROLE_EZSP && znp_alive())
        {
            role = UART_ROLE_ZSTACK;
        }
        else if (want != UART_ROLE_ZSTACK && ezsp_alive())
        {
            role = UART_ROLE_EZSP;
        }
        uart_driver_delete(PROBE_UART);
        }
    }
    idle_pin(rst, false);
    idle_pin(bsl, false);
    ESP_LOGI(TAG, "tx %d rx %d rst %d bsl %d -> role %d", tx, rx, rst, bsl, role);
    return role;
}
