#include "wsbridge.h"
#include "esp_http_server.h"
#include "uarts.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>

#define TAG "wsbridge"
#define WS_BUF 1024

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

// UART1 -> WebSocket (async frames). Exits when the handler stops the session.
static void uart_to_ws_task(void *arg)
{
    uint8_t *buf = malloc(WS_BUF);
    if (!buf)
    {
        vTaskDelete(NULL);
        return;
    }
    while (s_ws_run)
    {
        int n = uarts_probe_read(0, buf, WS_BUF, 30);
        if (n > 0 && s_ws_fd >= 0)
        {
            httpd_ws_frame_t out = {.final = true, .type = HTTPD_WS_TYPE_BINARY, .payload = buf, .len = n};
            if (httpd_ws_send_data_async(s_server, s_ws_fd, &out, NULL, NULL) != ESP_OK)
            {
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
    uart_flush_input(0);
    ESP_LOGI(TAG, "ws client attached");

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
                break; // CLOSE frame or peer closed the socket
            }
            if (in.len > 0 && in.len <= WS_BUF)
            {
                in.payload = buf;
                if (httpd_ws_recv_frame(req, &in, in.len) == ESP_OK &&
                    (in.type == HTTPD_WS_TYPE_BINARY || in.type == HTTPD_WS_TYPE_TEXT))
                {
                    uarts_probe_write(0, in.payload, in.len);
                }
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
    return ret;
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
