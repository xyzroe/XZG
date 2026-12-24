#include "sdkconfig.h"
#if CONFIG_XZG_ZIGBEE
#include "mqtt_stream.h"
#include <stdlib.h>
#include <string.h>
#include "esp_transport_tcp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// esp-mqtt sends a publish from one buffer that holds the whole payload. The client is therefore given this transport: plain
// TCP, except that the write of a publish started by mqtt_stream_publish() is replaced by a packet whose payload is generated
// piece by piece. That write runs inside esp_mqtt_client_publish(), so in the task of the caller and under the lock of the
// client: no other packet can get in between, and a failed write closes the connection as usual.

typedef struct { TaskHandle_t task; const char *topic; size_t len; int retain; zb_mqtt_gen_fn gen; void *ctx; } req_t;
typedef struct { esp_transport_handle_t tcp; int timeout_ms; } link_t;

static req_t *volatile s_req; // set by the owner of s_busy only
static SemaphoreHandle_t s_busy;

static bool write_all(void *arg, const void *data, size_t len)
{
    const link_t *l = arg;
    for (const char *p = data; len;)
    {
        int n = esp_transport_write(l->tcp, p, (int)len, l->timeout_ms);
        if (n <= 0) return false;
        p += n;
        len -= (size_t)n;
    }
    return true;
}

static bool write_packet(link_t *l, const req_t *r) // MQTT 3.1.1 PUBLISH, QoS 0
{
    size_t tl = strlen(r->topic), rest = 2 + tl + r->len;
    uint8_t h[7];
    int n = 0;
    h[n++] = 0x30 | (r->retain ? 1 : 0);
    do
    {
        h[n++] = (rest & 127) | (rest > 127 ? 128 : 0);
        rest >>= 7;
    } while (rest);
    h[n++] = (uint8_t)(tl >> 8);
    h[n++] = (uint8_t)tl;
    return write_all(l, h, (size_t)n) && write_all(l, r->topic, tl) && r->gen(r->ctx, write_all, l);
}

static esp_transport_handle_t tcp_of(esp_transport_handle_t t) { return esp_transport_get_context_data(t); }
static int t_connect(esp_transport_handle_t t, const char *host, int port, int ms) { return esp_transport_connect(tcp_of(t), host, port, ms); }
static int t_read(esp_transport_handle_t t, char *b, int len, int ms) { return esp_transport_read(tcp_of(t), b, len, ms); }
static int t_close(esp_transport_handle_t t) { return esp_transport_close(tcp_of(t)); }
static int t_poll_read(esp_transport_handle_t t, int ms) { return esp_transport_poll_read(tcp_of(t), ms); }
static int t_poll_write(esp_transport_handle_t t, int ms) { return esp_transport_poll_write(tcp_of(t), ms); }
static int t_destroy(esp_transport_handle_t t) { return esp_transport_destroy(tcp_of(t)); }
static int t_write(esp_transport_handle_t t, const char *b, int len, int ms)
{
    req_t *r = s_req;
    if (!r || r->task != xTaskGetCurrentTaskHandle()) return esp_transport_write(tcp_of(t), b, len, ms);
    s_req = NULL;
    link_t l = {tcp_of(t), ms};
    return write_packet(&l, r) ? len : -1; // len: the empty publish of mqtt_stream_publish() counts as sent
}

esp_transport_handle_t mqtt_stream_transport(void)
{
    if (!s_busy) s_busy = xSemaphoreCreateMutex();
    esp_transport_handle_t t = esp_transport_init(), tcp = esp_transport_tcp_init();
    if (!s_busy || !t || !tcp)
    {
        if (t) esp_transport_destroy(t);
        if (tcp) esp_transport_destroy(tcp);
        return NULL;
    }
    esp_transport_set_context_data(t, tcp);
    esp_transport_set_func(t, t_connect, t_read, t_write, t_close, t_poll_read, t_poll_write, t_destroy);
    return t;
}

int mqtt_stream_publish(esp_mqtt_client_handle_t c, const char *topic, size_t len, int retain, zb_mqtt_gen_fn gen, void *ctx)
{
    req_t r = {xTaskGetCurrentTaskHandle(), topic, len, retain, gen, ctx};
    if (!s_busy) return -1;
    xSemaphoreTake(s_busy, portMAX_DELAY);
    s_req = &r;
    int id = esp_mqtt_client_publish(c, topic, "", 0, 0, retain);
    if (s_req) // no write happened (not connected)
    {
        s_req = NULL;
        id = -1;
    }
    xSemaphoreGive(s_busy);
    return id;
}
#endif
