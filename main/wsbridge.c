#include "wsbridge.h"
#include "uarts.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_http_server.h"
#include "lwip/sockets.h"

#include <string.h>

#define TAG "wsbridge"
#define WS_BUF 2048

static volatile bool s_ws_active;
static int64_t s_ws_since;
static volatile int s_ws_fd = -1;
static volatile bool s_ws_run;
static volatile int s_ws_probe_idx;
static TaskHandle_t s_uart_task;

int wsbridge_active(void)
{
    return s_ws_active;
}

// Send an unmasked WS binary/pong frame directly over the socket (server -> client frames are never masked)
static bool ws_send_frame(int fd, int opcode, const uint8_t *payload, size_t len)
{
    uint8_t hdr[4];
    size_t hl = 2;
    hdr[0] = 0x80 | opcode;
    if (len < 126)
    {
        hdr[1] = len;
    }
    else if (len <= 0xFFFF)
    {
        hdr[1] = 126;
        hdr[2] = len >> 8;
        hdr[3] = len & 0xFF;
        hl = 4;
    }
    else
    {
        return false;
    }
    if (send(fd, hdr, hl, 0) < 0)
    {
        return false;
    }
    if (len && send(fd, payload, len, 0) < 0)
    {
        return false;
    }
    return true;
}

// UART1 -> WebSocket
static void uart_to_ws_task(void *arg)
{
    uint8_t *buf = malloc(1024);
    if (!buf)
    {
        s_uart_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    while (s_ws_run)
    {
        int n = uarts_probe_read(s_ws_probe_idx, buf, 1024, 30);
        if (n > 0 && s_ws_fd >= 0)
        {
            if (!ws_send_frame(s_ws_fd, 0x2, buf, n))
            {
                break;
            }
        }
    }
    free(buf);
    s_uart_task = NULL;
    vTaskDelete(NULL);
}

static int recv_full(int fd, uint8_t *buf, size_t len)
{
    size_t got = 0;
    while (got < len)
    {
        int n = recv(fd, buf + got, len - got, 0);
        if (n <= 0)
        {
            return -1;
        }
        got += n;
    }
    return got;
}

// Read one complete WS frame with a 20ms select() timeout. 0 = nothing, 1 = frame, -1 = closed.
static int ws_read_frame(int fd, uint8_t *buf, size_t buf_size, int *opcode, size_t *plen)
{
    fd_set rs;
    FD_ZERO(&rs);
    FD_SET(fd, &rs);
    struct timeval tv = {.tv_sec = 0, .tv_usec = 20000};
    if (select(fd + 1, &rs, NULL, NULL, &tv) <= 0)
    {
        return 0;
    }
    uint8_t h[2];
    if (recv_full(fd, h, 2) < 2)
    {
        return -1;
    }
    *opcode = h[0] & 0x0F;
    bool masked = (h[1] & 0x80) != 0;
    uint64_t len = h[1] & 0x7F;
    if (len == 126)
    {
        uint8_t e[2];
        if (recv_full(fd, e, 2) < 2)
        {
            return -1;
        }
        len = (e[0] << 8) | e[1];
    }
    else if (len == 127)
    {
        uint8_t e[8] = {0};
        if (recv_full(fd, e, 8) < 8)
        {
            return -1;
        }
        len = 0;
        for (int i = 0; i < 8; i++)
        {
            len = (len << 8) | e[i];
        }
    }
    uint8_t mask[4] = {0};
    if (masked && recv_full(fd, mask, 4) < 4)
    {
        return -1;
    }
    if (len > buf_size)
    {
        while (len)
        {
            uint8_t tmp[256];
            size_t c = len > sizeof(tmp) ? sizeof(tmp) : len;
            if (recv_full(fd, tmp, c) < 0)
            {
                return -1;
            }
            len -= c;
        }
        *plen = 0;
        return 1;
    }
    if (len && recv_full(fd, buf, len) < (int)len)
    {
        return -1;
    }
    if (masked)
    {
        for (size_t i = 0; i < len; i++)
        {
            buf[i] ^= mask[i % 4];
        }
    }
    *plen = len;
    return 1;
}

static esp_err_t ws_handler(httpd_req_t *req)
{
    // XZG-MT appends ?host=<bridge>&port=<tcp port>; on the gateway the port selects the UART
    int port = 6638;
    char qp[32];
    if (httpd_req_get_url_query_str(req, qp, sizeof(qp)) == ESP_OK)
    {
        char pv[12] = {0};
        if (httpd_query_key_value(qp, "port", pv, sizeof(pv)) == ESP_OK)
        {
            port = atoi(pv);
        }
    }
    s_ws_probe_idx = port == 6639 ? 1 : 0;

    if (uarts_clients() > 0 || s_ws_active)
    {
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_set_type(req, HTTPD_TYPE_TEXT);
        httpd_resp_sendstr(req, "radio busy");
        return ESP_FAIL;
    }

    uarts_exclusive(true);
    s_ws_active = true;
    s_ws_fd = httpd_req_to_sockfd(req);
    s_ws_since = esp_timer_get_time() / 1000;
    uarts_hold_begin(s_ws_probe_idx);
    ESP_LOGI(TAG, "ws client attached, fd=%d uart=%d", s_ws_fd, s_ws_probe_idx);

    s_ws_run = true;
    xTaskCreate(uart_to_ws_task, "ws_uart", 3072, NULL, 5, &s_uart_task);

    uint8_t *buf = malloc(WS_BUF);
    esp_err_t ret = ESP_OK;
    if (buf)
    {
        for (;;)
        {
            int opcode = 0;
            size_t plen = 0;
            int rc = ws_read_frame(s_ws_fd, buf, WS_BUF, &opcode, &plen);
            if (rc < 0)
            {
                break;
            }
            if (rc == 0)
            {
                continue;
            }
            if (opcode == 0x8)
            {
                ws_send_frame(s_ws_fd, 0x8, NULL, 0);
                break;
            }
            if (opcode == 0x9)
            {
                ws_send_frame(s_ws_fd, 0xA, buf, plen);
                continue;
            }
            if (plen > 0 && (opcode == 0x1 || opcode == 0x2))
            {
                uarts_probe_write(s_ws_probe_idx, buf, plen);
            }
        }
        free(buf);
    }

    s_ws_run = false;
    int wait = 100;
    while (s_uart_task && wait--)
    {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    uarts_hold_end(s_ws_probe_idx);
    uarts_exclusive(false);
    s_ws_active = false;
    s_ws_fd = -1;
    ESP_LOGI(TAG, "ws client detached after %lld ms", (long long)(esp_timer_get_time() / 1000 - s_ws_since));
    return ret;
}

static const httpd_uri_t ws_uri = {
    .uri = "/connect",
    .method = HTTP_GET,
    .handler = ws_handler,
};

esp_err_t wsbridge_register(httpd_handle_t server)
{
    return httpd_register_uri_handler(server, &ws_uri);
}
