#include "netlog.h"
#include "access.h"
#include "uarts.h"
#include "per.h"
#include "zb_ctl.h"
#include "soc/soc_caps.h"
#include "mqtt.h"

#define BUF_SIZE 1024
#define MAX_CONN MAX_SOCKET_CLIENTS

typedef struct
{
    int uart;
    int port;
    uart_link_t link;
    int clients[MAX_CONN];
    SemaphoreHandle_t lock;
    uint32_t connect_ms;
    uint32_t rx_bytes, tx_bytes;
} bridge_t;

static bridge_t s_br[2];
static int s_nbr;

// Exclusive flash mode (upstream issue #70): while a client is flashing the radio,
// new TCP clients are refused and MQTT publish is paused. Auto-leave after idle.
#define FLASH_IDLE_MS 300000 // 5 min without network -> UART traffic
static volatile bool s_exclusive;
static uint32_t s_last_rx_ms;

// Probe mode: while set, uart_rx_task drops bytes (short, bounded probe window).
static volatile bool s_probe_active;

static volatile bool s_rx_hold;

// idx 0 = UART1, 1 = UART2 -> slot in s_br (filled in start order, so UART2 is slot 0 when UART1 is off); -1 if not running
static int slot_of(int idx)
{
    for (int i = 0; i < s_nbr; i++)
    {
        if (s_br[i].uart == UART_NUM_1 + idx)
        {
            return i;
        }
    }
    return -1;
}

bool uarts_hold_begin(int idx)
{
    if ((idx = slot_of(idx)) < 0 || uarts_clients() > 0)
    {
        return false;
    }
    s_rx_hold = true;
    // uart_rx_task may be blocked in uart_read_bytes (20 ms window) and would swallow the first reply:
    // wait for it to park on the hold flag, then drop whatever it left behind.
    vTaskDelay(pdMS_TO_TICKS(30));
    uart_flush_input(s_br[idx].uart);
    return true;
}

void uarts_hold_end(int idx)
{
    s_rx_hold = false;
}

bool uarts_probe_begin(int idx)
{
    if ((idx = slot_of(idx)) < 0 || uarts_clients() > 0 || s_exclusive || s_rx_hold)
    {
        return false;
    }
    s_probe_active = true;
    vTaskDelay(pdMS_TO_TICKS(30)); // uart_rx_task may sit in a 20 ms read and swallow the first reply
    uart_flush_input(s_br[idx].uart);
    return true;
}

void uarts_probe_end(int idx)
{
    s_probe_active = false;
    if ((idx = slot_of(idx)) >= 0)
    {
        uart_flush_input(s_br[idx].uart);
    }
}

int uarts_probe_write(int idx, const uint8_t *data, size_t len)
{
    if ((idx = slot_of(idx)) < 0)
    {
        return -1;
    }
    return uart_write_bytes(s_br[idx].uart, data, len) < 0 ? -1 : (int)len;
}

int uarts_probe_read(int idx, uint8_t *buf, size_t len, int timeout_ms)
{
    if ((idx = slot_of(idx)) < 0)
    {
        return -1;
    }
    // uart_read_bytes() waits until `len` bytes or the timeout: block only for the first byte, then take
    // what is already buffered, so a short reply (BSL ACK) goes out at once instead of after the timeout.
    int n = uart_read_bytes(s_br[idx].uart, buf, 1, pdMS_TO_TICKS(timeout_ms));
    size_t avail = 0;
    if (n == 1 && len > 1 && uart_get_buffered_data_len(s_br[idx].uart, &avail) == ESP_OK && avail)
    {
        int m = uart_read_bytes(s_br[idx].uart, buf + 1, avail < len - 1 ? avail : len - 1, 0);
        n += m > 0 ? m : 0;
    }
    return n;
}

extern SysVarsStruct vars;

// WS pipe sessions register here (see wsbridge); they own the radio exclusively.
static volatile int s_pipe_clients;

void uarts_pipe_client(bool on)
{
    if (on) { s_pipe_clients++; } else if (s_pipe_clients > 0) { s_pipe_clients--; }
    per_socket_clients(uarts_clients());
}

int uarts_clients(void)
{
    int n = s_pipe_clients;
    for (int b = 0; b < s_nbr; b++)
    {
        for (int i = 0; i < MAX_CONN; i++)
        {
            n += s_br[b].clients[i] >= 0;
        }
    }
    return n;
}

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

bool uarts_stats(int idx, uart_stats_t *out)
{
    if ((idx = slot_of(idx)) < 0)
        return false;
    bridge_t *b = &s_br[idx];
    out->clients = 0;
    for (int i = 0; i < MAX_CONN; i++)
        out->clients += b->clients[i] >= 0;
    out->connect_ms = out->clients ? b->connect_ms : 0;
    out->rx_bytes = b->rx_bytes;
    out->tx_bytes = b->tx_bytes;
    return true;
}

static void clients_changed(void)
{
    int n = uarts_clients();
    vars.connectedClients = n;
    per_socket_clients(n);
}

static void hexlog(const char *dir, const uint8_t *d, int len)
{
    if (!esp_log_level_get("bridge") || esp_log_level_get("bridge") < ESP_LOG_DEBUG)
    {
        return;
    }
    char s[3 * 32 + 4];
    int n = len > 32 ? 32 : len;
    for (int i = 0; i < n; i++)
    {
        sprintf(s + 3 * i, "%02X ", d[i]);
    }
    s[3 * n] = 0;
    ESP_LOGD("bridge", "%s %d: %s%s", dir, len, s, len > n ? "..." : "");
}

static void drop_client(bridge_t *b, int i)
{
    close(b->clients[i]);
    b->clients[i] = -1;
    clients_changed();
}

// UART RX -> every TCP client (or UART0 in USB mode)
static void uart_rx_task(void *arg)
{
    bridge_t *b = arg;
    uint8_t *buf = malloc(BUF_SIZE);
    for (;;)
    {
        if (s_rx_hold)
        {
            vTaskDelay(pdMS_TO_TICKS(10)); // bytes stay in the driver ring for the WS owner
            continue;
        }
        if (s_probe_active)
        {
            vTaskDelay(pdMS_TO_TICKS(10)); // the probe owns the radio right now
            continue;
        }
        int n = uart_read_bytes(b->uart, buf, BUF_SIZE, pdMS_TO_TICKS(20));
        if (n <= 0)
        {
            continue;
        }
        hexlog("uart->net", buf, n);
        b->rx_bytes += n;
        if (b->link == USB)
        {
            uart_write_bytes(UART_NUM_0, buf, n);
            continue;
        }
        xSemaphoreTake(b->lock, portMAX_DELAY);
        for (int i = 0; i < MAX_CONN; i++)
        {
            if (b->clients[i] < 0)
            {
                continue;
            }
            int off = 0;
            while (off < n)
            {
                int w = send(b->clients[i], buf + off, n - off, 0);
                if (w <= 0)
                {
                    ESP_LOGW("bridge", "send error, errno %d, dropping client", errno);
                    drop_client(b, i);
                    break;
                }
                off += w;
            }
        }
        xSemaphoreGive(b->lock);
    }
}

// USB (UART0) -> bridged UART
static void usb_rx_task(void *arg)
{
    bridge_t *b = arg;
    uint8_t *buf = malloc(BUF_SIZE);
    for (;;)
    {
        int n = uart_read_bytes(UART_NUM_0, buf, BUF_SIZE, pdMS_TO_TICKS(20));
        if (n > 0)
        {
            uart_write_bytes(b->uart, buf, n);
        }
    }
}

// TCP server: accept + read from all clients with select()
static void tcp_task(void *arg)
{
    bridge_t *b = arg;
    int ls = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (ls < 0)
    {
        ESP_LOGE("bridge", "socket failed: errno %d", errno);
        vTaskDelete(NULL);
        return;
    }
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(b->port), .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (bind(ls, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(ls, MAX_CONN) != 0)
    {
        ESP_LOGE("bridge", "bind/listen on %d failed: errno %d", b->port, errno);
        close(ls);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI("bridge", "TCP server on port %d -> UART%d", b->port, b->uart);
    uint8_t *buf = malloc(BUF_SIZE);

    for (;;)
    {
        if (s_exclusive && (uint32_t)(now_ms() - s_last_rx_ms) > FLASH_IDLE_MS)
        {
            ESP_LOGW("bridge", "flash mode idle timeout, leaving");
            uarts_exclusive(false);
        }
        if (s_probe_active)
        {
            // a firmware probe (radio_info / BSL identify) owns the radio: new clients wait in the backlog
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(ls, &rs);
        int maxfd = ls;
        for (int i = 0; i < MAX_CONN; i++)
        {
            int fd = b->clients[i];
            if (fd >= 0)
            {
                FD_SET(fd, &rs);
                maxfd = fd > maxfd ? fd : maxfd;
            }
        }
        struct timeval tv = {.tv_sec = 1};
        if (select(maxfd + 1, &rs, NULL, NULL, &tv) <= 0)
        {
            continue;
        }

        if (FD_ISSET(ls, &rs))
        {
            struct sockaddr_in ca;
            socklen_t cl = sizeof(ca);
            int s = accept(ls, (struct sockaddr *)&ca, &cl);
            if (s >= 0 && !access_fd_allowed(s, ACC_SVC_BRIDGE))
            {
                close(s);
                s = -1;
            }
            if (s >= 0)
            {
                if (s_exclusive && uarts_clients() > 0)
                {
                    // flash mode: the flashing client is already connected, refuse everyone else
                    char ip[16];
                    inet_ntoa_r(ca.sin_addr, ip, sizeof(ip));
                    ESP_LOGW("bridge", "flash mode: refusing client %s on port %d", ip, b->port);
                    close(s);
                    goto refused; // lock not taken on this path
                }
                int slot = -1;
                xSemaphoreTake(b->lock, portMAX_DELAY);
                for (int i = 0; i < MAX_CONN && slot < 0; i++)
                {
                    slot = b->clients[i] < 0 ? i : -1;
                }
                if (slot >= 0)
                {
                    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
                    setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
                    struct timeval st = {.tv_sec = 2};
                    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &st, sizeof(st));
                    if (uarts_clients() == 0)
                        b->connect_ms = now_ms();
                    b->clients[slot] = s;
                    char ip[16];
                    inet_ntoa_r(ca.sin_addr, ip, sizeof(ip));
                    ESP_LOGI("bridge", "client %s on port %d (slot %d)", ip, b->port, slot);
                    clients_changed();
                }
                else
                {
                    ESP_LOGW("bridge", "no free slot on port %d", b->port);
                    close(s);
                }
                xSemaphoreGive(b->lock);
refused:;
            }
        }

        for (int i = 0; i < MAX_CONN; i++)
        {
            int fd = b->clients[i];
            if (fd < 0 || !FD_ISSET(fd, &rs))
            {
                continue;
            }
            int n = recv(fd, buf, BUF_SIZE, 0);
            if (n <= 0)
            {
                ESP_LOGI("bridge", "client closed (slot %d, port %d)", i, b->port);
                xSemaphoreTake(b->lock, portMAX_DELAY);
                drop_client(b, i);
                xSemaphoreGive(b->lock);
            }
            else
            {
                hexlog("net->uart", buf, n);
                b->tx_bytes += n;
                s_last_rx_ms = now_ms();
                uart_write_bytes(b->uart, buf, n);
            }
        }
    }
}

static bool start_one(const UartConfig *c, int uart_num, bool usb_mode)
{
    if (c->txPin == GPIO_NUM_NC || c->rxPin == GPIO_NUM_NC || c->uartLink == OFF)
    {
        return false;
    }
    bridge_t *b = &s_br[s_nbr++];
    b->uart = uart_num;
    b->port = c->tcpPort ? c->tcpPort : 6638;
    b->link = (usb_mode && uart_num == UART_NUM_1) ? USB : LAN;
    b->lock = xSemaphoreCreateMutex();
    for (int i = 0; i < MAX_CONN; i++)
    {
        b->clients[i] = -1;
    }

    const uart_config_t cfg = {
        .baud_rate = 9600 * (c->baudRate ? c->baudRate : 12),
        .data_bits = c->dataBits == 7 ? UART_DATA_7_BITS : UART_DATA_8_BITS,
        .parity = c->parity == 1 ? UART_PARITY_ODD : (c->parity == 2 ? UART_PARITY_EVEN : UART_PARITY_DISABLE),
        .stop_bits = c->stopBits == 2 ? UART_STOP_BITS_2 : UART_STOP_BITS_1,
        .flow_ctrl = c->flowCtrl ? UART_HW_FLOWCTRL_CTS_RTS : UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 122,
        .source_clk = UART_SCLK_DEFAULT,
    };
    // wrong pins from the web UI must not crash the device: log and skip this bridge
    if (uart_driver_install(uart_num, BUF_SIZE * 4, BUF_SIZE * 2, 0, NULL, 0) != ESP_OK ||
        uart_param_config(uart_num, &cfg) != ESP_OK ||
        uart_set_pin(uart_num, c->txPin, c->rxPin,
                     c->flowCtrl ? c->rtsPin : UART_PIN_NO_CHANGE,
                     c->flowCtrl ? c->ctsPin : UART_PIN_NO_CHANGE) != ESP_OK)
    {
        ESP_LOGE("bridge", "UART%d: invalid pins tx %d rx %d, bridge not started", uart_num, c->txPin, c->rxPin);
        uart_driver_delete(uart_num);
        s_nbr--;
        return false;
    }
    ESP_LOGI("bridge", "UART%d tx %d rx %d baud %d, %s", uart_num, c->txPin, c->rxPin, cfg.baud_rate,
             b->link == USB ? "USB" : "TCP");

    xTaskCreate(uart_rx_task, "uart_rx", 4096, b, 6, NULL);
    if (b->link == USB)
    {
        const uart_config_t usb_cfg = {.baud_rate = cfg.baud_rate, .data_bits = UART_DATA_8_BITS,
                                       .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1,
                                       .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
        ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, BUF_SIZE * 2, BUF_SIZE * 2, 0, NULL, 0));
        ESP_ERROR_CHECK(uart_param_config(UART_NUM_0, &usb_cfg));
        netlog_stdout_block(true); // console logs would corrupt the USB bridge; network log sinks keep working
        xTaskCreate(usb_rx_task, "usb_rx", 4096, b, 6, NULL);
    }
    else
    {
        xTaskCreate(tcp_task, "tcp_srv", 4096, b, 5, NULL);
    }
    return true;
}

bool uarts_set_baud(int idx, int baud)
{
    if ((idx = slot_of(idx)) < 0 || baud < 1200 || baud > 2000000)
    {
        return false;
    }
    if (uart_set_baudrate(s_br[idx].uart, baud) != ESP_OK)
    {
        return false;
    }
    ESP_LOGI("bridge", "UART%d baud -> %d", s_br[idx].uart, baud);
    return true;
}

void uarts_exclusive(bool on)
{
    s_last_rx_ms = now_ms();
    if (s_exclusive == on)
    {
        return;
    }
    s_exclusive = on;
    mqtt_suspend(on); // no publishes while a client owns the radio
    ESP_LOGW("bridge", "flash mode %s", on ? "ON: new clients refused, MQTT paused" : "off");
}

bool uarts_flash_mode(void) { return s_exclusive; }

void uarts_start(const ThisConfigStruct *hw, bool usb_mode)
{
    zb_ctl_init(hw);
    start_one(&hw->uart1, UART_NUM_1, usb_mode);
#if SOC_UART_HP_NUM > 2
    start_one(&hw->uart2, UART_NUM_2, false);
#endif
}
