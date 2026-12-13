// Local UART transport (skeleton, stage 2): pins are configured by the glue (UartConfig) before open().
#include "driver/uart.h"
#include "zb_port.h"
#include "zb_transport.h"

static const char *TAG = "zb_uart";
static int s_uart = -1;
static zb_transport_stats_t s_stats; // file-scope: survives adapter re-init

static esp_err_t u_open(const zb_transport_cfg_t *c)
{
    uart_config_t uc = {
        .baud_rate = (int)(c->baud ? c->baud : 115200),
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = c->rtscts ? UART_HW_FLOWCTRL_CTS_RTS : UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 100,
        .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t e = uart_param_config(c->uart_num, &uc);
    if (e == ESP_OK && c->tx_pin >= 0 && c->rx_pin >= 0)
        e = uart_set_pin(c->uart_num, c->tx_pin, c->rx_pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (e == ESP_OK && !uart_is_driver_installed(c->uart_num))
        e = uart_driver_install(c->uart_num, 2048, 1024, 0, NULL, 0);
    if (e == ESP_OK)
        uart_flush_input(c->uart_num);
    if (e == ESP_OK)
        s_uart = c->uart_num;
    if (e == ESP_OK)
        s_stats.connects++;
    else
        s_stats.errors++;
    ZB_LOGI(TAG, "uart%d tx %d rx %d @%u: %s", c->uart_num, c->tx_pin, c->rx_pin, (unsigned)uc.baud_rate, esp_err_to_name(e));
    return e;
}
static int u_read(uint8_t *buf, size_t len, uint32_t ms)
{
    if (s_uart < 0)
        return -1;
    int n = uart_read_bytes(s_uart, buf, len, pdMS_TO_TICKS(ms));
    if (n > 0)
        s_stats.rx_bytes += n;
    return n < 0 ? -1 : n;
}
static int u_write(const uint8_t *buf, size_t len)
{
    if (s_uart < 0)
        return -1;
    int n = uart_write_bytes(s_uart, buf, len);
    if (n > 0)
        s_stats.tx_bytes += n;
    else
        s_stats.errors++;
    return n;
}
static void u_close(void)
{
    if (s_uart >= 0)
        uart_driver_delete(s_uart);
    s_uart = -1;
}
static void u_stats(zb_transport_stats_t *out) { *out = s_stats; }

const zb_transport_t zb_transport_uart = {"uart", u_open, u_read, u_write, u_close, u_stats};
