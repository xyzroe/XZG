#include "board.h"
#include "utils/ip6util.h"
#include "netlog.h"
#include "access.h"
#include "uarts.h"
#include "per.h"
#include "zb_ctl.h"
#include "soc/soc_caps.h"
#include "mqtt.h"
#if CONFIG_XZG_ZIGBEE
#include "zigbee_glue.h"
#endif

#include "mt_tap.h"
#include "mt.h"

#define BUF_SIZE 1024
#define MAX_CONN MAX_SOCKET_CLIENTS

typedef struct
{
    int uart;
    int port;
    uart_link_t link;
    int clients[MAX_CONN];
    SemaphoreHandle_t lock;
    mtap_t *tap;              // Z-Stack frame tap (uarts_znp_inject), fed from the start so it is always in sync
    SemaphoreHandle_t tap_mx; // tap + host->radio writes
    SemaphoreHandle_t tap_sem;
    volatile int tap_st;      // status of our SRSP
    uint32_t connect_ms;
    uint32_t rx_bytes, tx_bytes;
    uint8_t *raw, *buf, *io;  // task buffers, allocated in start_one (a failed malloc must never reach a task loop)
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

// uart_rx_task may sit in a 20 ms read and swallow the first reply: let it park on the flag, drop leftovers
static void settle_flush(int slot)
{
    vTaskDelay(pdMS_TO_TICKS(30));
    uart_flush_input(s_br[slot].uart);
}

// a host that leaves (or a new one) may stop mid-frame: the tap tracks frames from scratch
static void tap_resync(bridge_t *b, bool tx, bool rx)
{
    xSemaphoreTake(b->tap_mx, portMAX_DELAY);
    if (tx) { b->tap->tx = (mtp_t){0}; }
    if (rx) { b->tap->rx = (mtp_t){0}; b->tap->hold = false; }
    xSemaphoreGive(b->tap_mx);
}

bool uarts_probe_begin(int idx)
{
    if ((idx = slot_of(idx)) < 0 || uarts_clients() > 0 || s_exclusive)
    {
        return false;
    }
    s_probe_active = true;
    settle_flush(idx);
    tap_resync(&s_br[idx], false, true); // the probe takes the radio's bytes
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

static int bridge_clients(const bridge_t *b)
{
    int n = 0;
    for (int i = 0; i < MAX_CONN; i++)
    {
        n += b->clients[i] >= 0;
    }
    return n;
}

int uarts_clients(void)
{
    int n = 0;
    for (int b = 0; b < s_nbr; b++)
    {
        n += bridge_clients(&s_br[b]);
    }
    return n;
}

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

bool uarts_stats(int idx, uart_stats_t *out)
{
    if ((idx = slot_of(idx)) < 0)
        return false;
    bridge_t *b = &s_br[idx];
    out->clients = bridge_clients(b);
    out->connect_ms = out->clients ? b->connect_ms : 0;
    out->rx_bytes = b->rx_bytes;
    out->tx_bytes = b->tx_bytes;
    return true;
}

bool uarts_port_stats(int idx, uart_stats_t *out)
{
    if (uarts_stats(idx, out))
        return true;
#if CONFIG_XZG_ZIGBEE
    if (zigbee_glue_line() == idx + 1 && zigbee_line_bytes(&out->rx_bytes, &out->tx_bytes))
    {
        out->clients = 0;
        out->connect_ms = 0;
        return true;
    }
#endif
    return false;
}

static void clients_changed(void)
{
    int n = uarts_clients();
    vars.connectedClients = n;
    per_socket_clients(n);
}

static void hexlog(const char *dir, const uint8_t *d, int len)
{
    if (esp_log_level_get("bridge") < ESP_LOG_DEBUG)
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
    tap_resync(b, true, false);
    close(b->clients[i]);
    b->clients[i] = -1;
    clients_changed();
}

// UART RX -> every TCP client (or UART0 in USB mode)
// host -> radio bytes: one lock with uarts_znp_inject so an injected frame never lands inside a host frame
static void host_write(bridge_t *b, const uint8_t *d, int n)
{
    xSemaphoreTake(b->tap_mx, portMAX_DELAY);
    uart_write_bytes(b->uart, d, n);
    mtap_tx(b->tap, d, (size_t)n);
    xSemaphoreGive(b->tap_mx);
}

static void uart_rx_task(void *arg)
{
    bridge_t *b = arg;
    uint8_t *raw = b->raw, *buf = b->buf;
    for (;;)
    {
        if (s_probe_active) // a probe owns the radio; bytes stay in the driver ring
        {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        int n = uart_read_bytes(b->uart, raw, BUF_SIZE, pdMS_TO_TICKS(20));
        if (n <= 0)
        {
            continue;
        }
        int st = -1;
        xSemaphoreTake(b->tap_mx, portMAX_DELAY);
        n = (int)mtap_rx(b->tap, raw, (size_t)n, buf, &st); // our injected SRSP taken out, the rest unchanged
        xSemaphoreGive(b->tap_mx);
        if (st >= 0)
        {
            b->tap_st = st;
            xSemaphoreGive(b->tap_sem);
        }
        if (n <= 0)
        {
            continue;
        }
        hexlog("uart->net", buf, n);
        if (b->link == USB)
        {
            b->rx_bytes += n;
            uart_write_bytes(UART_NUM_0, buf, n);
            continue;
        }
        xSemaphoreTake(b->lock, portMAX_DELAY);
        bool delivered = false;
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
                    ESP_LOGW("bridge", "send %d, drop client", errno);
                    drop_client(b, i);
                    break;
                }
                off += w;
            }
            delivered = true;
        }
        // count only bytes a real bridge client received: with no client (idle UART, line noise, or the radio
        // serving our own zigbee TCP client elsewhere) the bytes are dropped and must not show up as bridge traffic
        if (delivered)
            b->rx_bytes += n;
        xSemaphoreGive(b->lock);
    }
}

// USB (UART0) -> bridged UART
static void usb_rx_task(void *arg)
{
    bridge_t *b = arg;
    uint8_t *buf = b->io;
    for (;;)
    {
        int n = uart_read_bytes(UART_NUM_0, buf, BUF_SIZE, pdMS_TO_TICKS(20));
        if (n > 0)
        {
            host_write(b, buf, n);
        }
    }
}

// TCP server: accept + read from all clients with select()
static void tcp_task(void *arg)
{
    bridge_t *b = arg;
    // one dual-stack socket: IPv6 clients and IPv4 clients (as ::ffff:a.b.c.d) on the same port
    int ls = socket(AF_INET6, SOCK_STREAM, IPPROTO_IP);
    if (ls < 0)
    {
        ESP_LOGE("bridge", "socket err %d", errno);
        vTaskDelete(NULL);
        return;
    }
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    int v6only = 0;
    setsockopt(ls, IPPROTO_IPV6, IPV6_V6ONLY, &v6only, sizeof(v6only));
    struct sockaddr_in6 a = {.sin6_family = AF_INET6, .sin6_port = htons(b->port), .sin6_addr = IN6ADDR_ANY_INIT};
    if (bind(ls, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(ls, MAX_CONN) != 0)
    {
        ESP_LOGE("bridge", "listen %d err %d", b->port, errno);
        close(ls);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI("bridge", "TCP :%d -> UART%d", b->port, b->uart);
    uint8_t *buf = b->io;

    for (;;)
    {
        if (s_exclusive && (uint32_t)(now_ms() - s_last_rx_ms) > FLASH_IDLE_MS)
        {
            ESP_LOGW("bridge", "flash idle timeout");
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
            struct sockaddr_storage ca;
            socklen_t cl = sizeof(ca);
            int s = accept(ls, (struct sockaddr *)&ca, &cl);
            if (s >= 0 && !access_fd_allowed(s, ACC_SVC_BRIDGE))
            {
                close(s);
                s = -1;
            }
            if (s >= 0)
            {
                char ip[48];
                ipu_addr_t pa;
                if (ipu_from_sockaddr(&pa, (struct sockaddr *)&ca))
                    ipu_ntop(&pa, ip, sizeof(ip)); // IPv4 clients show as a.b.c.d, not ::ffff:a.b.c.d
                else
                    strcpy(ip, "?");
                int slot = -1;
                xSemaphoreTake(b->lock, portMAX_DELAY);
                if (s_exclusive && uarts_clients() > 0)
                {
                    // flash mode: the flashing client is already connected, refuse everyone else
                    ESP_LOGW("bridge", "flash: refuse %s:%d", ip, b->port);
                }
                else
                {
                    for (int i = 0; i < MAX_CONN && slot < 0; i++)
                    {
                        slot = b->clients[i] < 0 ? i : -1;
                    }
                    if (slot < 0)
                    {
                        ESP_LOGW("bridge", "no slot :%d", b->port);
                    }
                }
                if (slot >= 0)
                {
                    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
                    setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
                    struct timeval st = {.tv_sec = 2};
                    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &st, sizeof(st));
                    if (uarts_clients() == 0)
                        b->connect_ms = now_ms();
                    tap_resync(b, true, false);
                    b->clients[slot] = s;
                    ESP_LOGI("bridge", "client %s :%d slot %d", ip, b->port, slot);
                    clients_changed();
                }
                else
                {
                    close(s);
                }
                xSemaphoreGive(b->lock);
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
                ESP_LOGI("bridge", "closed slot %d :%d", i, b->port);
                xSemaphoreTake(b->lock, portMAX_DELAY);
                drop_client(b, i);
                xSemaphoreGive(b->lock);
            }
            else
            {
                hexlog("net->uart", buf, n);
                b->tx_bytes += n;
                s_last_rx_ms = now_ms();
                host_write(b, buf, n);
            }
        }
    }
}

static bool start_one(const UartConfig *c, int uart_num)
{
    if (uart_mode(c) == PORT_MODE_LOCAL) // local coordinator owns this UART (https://github.com/xyzroe/xzg_zigbee_coordinator/blob/main/docs/ZIGBEE_INTERFACES.md §6)
        return false;
    if (c->txPin == GPIO_NUM_NC || c->rxPin == GPIO_NUM_NC || c->uartLink == OFF)
    {
        return false;
    }
    bridge_t *b = &s_br[s_nbr++];
    b->uart = uart_num;
    b->port = c->tcpPort ? c->tcpPort : 6638;
    b->link = uart_mode(c) == PORT_MODE_USB ? USB : LAN;
    b->lock = xSemaphoreCreateMutex();
    b->tap = calloc(1, sizeof(mtap_t));
    b->tap_mx = xSemaphoreCreateMutex();
    b->tap_sem = xSemaphoreCreateBinary();
    b->raw = malloc(BUF_SIZE);
    b->buf = malloc(BUF_SIZE + sizeof(b->tap->fb));
    b->io = malloc(BUF_SIZE); // usb_rx_task or tcp_task buffer
    if (!b->tap || !b->tap_mx || !b->tap_sem || !b->raw || !b->buf || !b->io)
    {
        ESP_LOGE("bridge", "UART%d: out of memory, bridge not started", uart_num);
        free(b->tap); free(b->raw); free(b->buf); free(b->io);
        b->tap = NULL; b->raw = b->buf = b->io = NULL;
        s_nbr--;
        return false;
    }
    mtap_init(b->tap, 0, 0);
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
        ESP_LOGE("bridge", "UART%d bad pins %d/%d", uart_num, c->txPin, c->rxPin);
        uart_driver_delete(uart_num);
        s_nbr--;
        return false;
    }
    ESP_LOGI("bridge", "UART%d %d:%d baud %d %s", uart_num, c->txPin, c->rxPin, cfg.baud_rate,
             b->link == USB ? "USB" : "TCP");

    if (xTaskCreate(uart_rx_task, "uart_rx", 4096, b, 6, NULL) != pdPASS)
    {
        ESP_LOGE("bridge", "UART%d: no task, bridge not started", uart_num);
        uart_driver_delete(uart_num);
        free(b->tap); free(b->raw); free(b->buf); free(b->io);
        b->tap = NULL; b->raw = b->buf = b->io = NULL;
        s_nbr--;
        return false;
    }
    if (b->link == USB)
    {
        const uart_config_t usb_cfg = {.baud_rate = cfg.baud_rate, .data_bits = UART_DATA_8_BITS,
                                       .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1,
                                       .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
        ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, BUF_SIZE * 2, BUF_SIZE * 2, 0, NULL, 0));
        ESP_ERROR_CHECK(uart_param_config(UART_NUM_0, &usb_cfg));
        zb_ctl_set_usb(uart_num - 1, true); // RST/BSL idle = released, the USB-UART chip may drive the same nets
        if (xTaskCreate(usb_rx_task, "usb_rx", 4096, b, 6, NULL) == pdPASS)
            netlog_stdout_block(true); // console logs would corrupt the USB bridge; network log sinks keep working
        else
            ESP_LOGE("bridge", "UART%d: no usb_rx task, USB side off", uart_num);
    }
    else
    {
        if (xTaskCreate(tcp_task, "tcp_srv", 4096, b, 5, NULL) != pdPASS)
            ESP_LOGE("bridge", "UART%d: no tcp_srv task, TCP side off", uart_num);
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
    if (s_br[idx].link == USB)
    {
        if (uart_set_baudrate(UART_NUM_0, baud) != ESP_OK) // the USB side follows (the USB-UART chip just forwards bits)
            ESP_LOGW("bridge", "USB baud %d failed", baud);
    }
    ESP_LOGI("bridge", "UART%d baud %d", s_br[idx].uart, baud);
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
    ESP_LOGW("bridge", "flash mode %s", on ? "on" : "off");
}

bool uarts_flash_mode(void) { return s_exclusive; }

void uarts_start(const ThisConfigStruct *hw)
{
    zb_ctl_init(hw);
    start_one(&hw->uart1, UART_NUM_1);
#if SOC_UART_HP_NUM > 2
    start_one(&hw->uart2, UART_NUM_2);
#endif
}

int uarts_znp_inject(int idx, uint8_t cmd0, uint8_t cmd1, const uint8_t *pl, uint8_t n, int timeout_ms)
{
    int slot = slot_of(idx);
    if (slot < 0 || s_probe_active || s_exclusive)
    {
        return -1;
    }
    bridge_t *b = &s_br[slot];
    uint8_t f[MT_MAX_DATA + 5];
    size_t fl = mt_encode((uint16_t)(cmd0 << 8 | cmd1), pl, n, f, sizeof(f));
    if (!fl)
    {
        return -1;
    }
    for (int w = 0;; w += 5) // between two host frames (a host frame is written in one go within a few ms)
    {
        xSemaphoreTake(b->tap_mx, portMAX_DELAY);
        if (mtap_idle_tx(b->tap) && (b->tap->qn == 0 || (b->tap->cmd0 == cmd0 && b->tap->cmd1 == cmd1)))
        {
            break;
        }
        xSemaphoreGive(b->tap_mx);
        if (w >= 500)
        {
            return -1;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    b->tap->cmd0 = cmd0;
    b->tap->cmd1 = cmd1;
    xSemaphoreTake(b->tap_sem, 0); // drop a stale give
    uart_write_bytes(b->uart, f, fl);
    mtap_push(b->tap, true);
    xSemaphoreGive(b->tap_mx);
    // a late SRSP is still taken out (its FIFO slot stays), it only no longer reaches this caller
    return xSemaphoreTake(b->tap_sem, pdMS_TO_TICKS(timeout_ms)) == pdTRUE ? b->tap_st : -1;
}
