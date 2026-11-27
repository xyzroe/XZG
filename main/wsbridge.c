#include "wsbridge.h"
#include "uarts.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_http_server.h"

#include <string.h>

#define TAG "wsbridge"
#define WS_BUF 2048

static volatile bool s_ws_active;
static int64_t s_ws_since;
static httpd_handle_t s_server;
static volatile int s_ws_fd = -1;
static volatile bool s_ws_run;
static TaskHandle_t s_uart_task;

int wsbridge_active(void)
{
    return s_ws_active;
}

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
        int n = uarts_probe_read(0, buf, 1024, 30);
        if (n > 0 && s_ws_fd >= 0)
        {
            ESP_LOGI(TAG, "uart->ws %d bytes", n);
            if (!ws_send_frame(s_ws_fd, 0x2, buf, n))
            {
                ESP_LOGE(TAG, "ws send failed");
                break;
            }
        }
    }
    free(buf);
    s_uart_task = NULL;
    vTaskDelete(NULL);
}

static esp_err_t ws_handler(httpd_req_t *req)
{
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
    uarts_hold_begin(0);
    ESP_LOGI(TAG, "ws client attached, fd=%d", s_ws_fd);

    s_ws_run = true;
    xTaskCreate(uart_to_ws_task, "ws_uart", 3072, NULL, 5, &s_uart_task);

    uint8_t *buf = malloc(WS_BUF);
    esp_err_t ret = ESP_OK;
    if (buf)
    {
        for (;;)
        {
            httpd_ws_frame_t in = {.final = true, .type = HTTPD_WS_TYPE_BINARY, .payload = NULL, .len = 0};
            ret = httpd_ws_recv_frame(req, &in, 0);
            if (ret != ESP_OK)
            {
                break; // closed or fatal
            }
            if (in.len == 0)
            {
                break; // control frame handled internally (close) or empty
            }
            if (in.len > WS_BUF)
            {
                ESP_LOGW(TAG, "frame %u bytes exceeds buffer, dropped", (unsigned)in.len);
                break;
            }
            in.payload = buf;
            ret = httpd_ws_recv_frame(req, &in, in.len);
            if (ret != ESP_OK)
            {
                break;
            }
            if (in.type == HTTPD_WS_TYPE_CLOSE)
            {
                break;
            }
            if (in.len > 0 && (in.type == HTTPD_WS_TYPE_BINARY || in.type == HTTPD_WS_TYPE_TEXT))
            {
                ESP_LOGI(TAG, "ws->uart %u bytes (type %d)", (unsigned)in.len, in.type);
                uarts_probe_write(0, in.payload, in.len);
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
    uarts_hold_end(0);
    uarts_exclusive(false);
    s_ws_active = false;
    s_ws_fd = -1;
    ESP_LOGI(TAG, "ws client detached after %lld ms", (long long)(esp_timer_get_time() / 1000 - s_ws_since));
    return ret == ESP_OK ? ESP_OK : ret;
}

static const httpd_uri_t ws_uri = {
    .uri = "/connect",
    .method = HTTP_GET,
    .handler = ws_handler,
    .is_websocket = true,
    .handle_ws_control_frames = true,
};

esp_err_t wsbridge_register(httpd_handle_t server)
{
    s_server = server;
    return httpd_register_uri_handler(server, &ws_uri);
}
