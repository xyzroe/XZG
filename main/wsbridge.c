#include "access.h"
#include "wsbridge.h"
#include "uarts.h"
#include "mtbridge.h"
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

// Send one unmasked WS frame (server -> client frames are never masked) in a single send().
// `data` must have 4 spare bytes in front of it (data[-4..-1]) for the header.
static bool ws_send_frame(int fd, int opcode, uint8_t *data, size_t len)
{
    uint8_t *f = data;
    size_t hl = 2;
    if (len > 0xFFFF)
    {
        return false;
    }
    if (len < 126)
    {
        f = data - 2;
        f[1] = len;
    }
    else
    {
        f = data - 4;
        f[1] = 126;
        f[2] = len >> 8;
        f[3] = len & 0xFF;
        hl = 4;
    }
    f[0] = 0x80 | opcode;
    return send(fd, f, hl + len, 0) >= 0;
}

// UART -> WebSocket
static void uart_to_ws_task(void *arg)
{
    uint8_t *buf = malloc(4 + 1024);
    if (!buf)
    {
        s_uart_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    while (s_ws_run)
    {
        int n = uarts_probe_read(s_ws_probe_idx, buf + 4, 1024, 30);
        if (n > 0 && s_ws_fd >= 0)
        {
            if (!ws_send_frame(s_ws_fd, 0x2, buf + 4, n))
            {
                break; // socket gone; httpd closes the session and ws_sess_free() tears down
            }
        }
    }
    free(buf);
    s_uart_task = NULL;
    vTaskDelete(NULL);
}

// Session teardown: runs when httpd frees the session ctx (WS CLOSE, TCP drop, handler error).
static void ws_sess_free(void *ctx)
{
    s_ws_run = false;
    int wait = 100;
    while (s_uart_task && wait--)
    {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    uarts_pipe_client(false);
    uarts_hold_end(s_ws_probe_idx);
    uarts_exclusive(false);
    s_ws_active = false;
    s_ws_fd = -1;
    ESP_LOGI(TAG, "ws client detached after %lld ms", (long long)(esp_timer_get_time() / 1000 - s_ws_since));
}

// Called by httpd before the 101 handshake: attach the session or refuse with 503.
static esp_err_t ws_pre_handshake(httpd_req_t *req)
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

    if (uarts_clients() > 0 || s_ws_active)
    {
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_set_type(req, HTTPD_TYPE_TEXT);
        httpd_resp_sendstr(req, "radio busy");
        return ESP_FAIL;
    }

    s_ws_probe_idx = mtbridge_port_idx(port);
    s_ws_fd = httpd_req_to_sockfd(req);
    int one = 1; // stop-and-wait traffic: Nagle would hold a reply frame until the client ACKs the previous one
    setsockopt(s_ws_fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    s_ws_since = esp_timer_get_time() / 1000;
    uarts_exclusive(true);
    s_ws_active = true;
    uarts_hold_begin(s_ws_probe_idx);
    uarts_pipe_client(true); // counts as a client: flash mode refuses TCP clients meanwhile
    ESP_LOGI(TAG, "ws client attached, fd=%d uart=%d", s_ws_fd, s_ws_probe_idx);

    s_ws_run = true;
    xTaskCreate(uart_to_ws_task, "ws_uart", 3072, NULL, 5, &s_uart_task);

    static char marker;
    req->sess_ctx = &marker; // non-NULL marker; httpd calls ws_sess_free() when the session ends
    req->free_ctx = ws_sess_free;
    return ESP_OK;
}

// One call per incoming TEXT/BINARY frame (PING/CLOSE are answered by httpd itself).
static esp_err_t ws_handler(httpd_req_t *req)
{
    if (req->method == HTTP_GET)
    {
        // plain GET without a WebSocket upgrade
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "websocket upgrade required");
        return ESP_FAIL;
    }

    httpd_ws_frame_t frame = {0};
    esp_err_t err = httpd_ws_recv_frame(req, &frame, 0);
    if (err != ESP_OK)
    {
        return err;
    }
    if (frame.len == 0 || frame.len > WS_BUF)
    {
        return frame.len ? ESP_FAIL : ESP_OK;
    }
    uint8_t *buf = malloc(frame.len);
    if (!buf)
    {
        return ESP_ERR_NO_MEM;
    }
    frame.payload = buf;
    err = httpd_ws_recv_frame(req, &frame, frame.len);
    if (err == ESP_OK && (frame.type == HTTPD_WS_TYPE_TEXT || frame.type == HTTPD_WS_TYPE_BINARY))
    {
        uarts_probe_write(s_ws_probe_idx, buf, frame.len);
    }
    free(buf);
    return err;
}

static const httpd_uri_t ws_uri = {
    .uri = "/connect",
    .method = HTTP_GET,
    .handler = ws_handler,
    .is_websocket = true,
    .ws_pre_handshake_cb = ws_pre_handshake,
};

esp_err_t wsbridge_register(httpd_handle_t server)
{
    return access_register(server, &ws_uri);
}
