// Network logging: ESP_LOGx output to UDP / TCP / HTTP POST / MQTT / SSE.
//
// Adapted from esp-idf-net-logging (https://github.com/nopnop2002/esp-idf-net-logging)
// MIT License, Copyright (c) 2022 nopnop2002. Rewritten for XZG_esp-idf:
//  - the vprintf hook never blocks, allocates or asserts: lines go zero-copy into one small ring per
//    ENABLED sink (send with 0 timeout, full ring = counted drop); disabled sinks cost no heap;
//  - sinks start/stop/reconfigure at runtime from logCfg, wait for the network, reconnect with backoff;
//  - MQTT reuses the device client (mqtt.c), SSE runs on the existing httpd (GET /log-stream);
//  - lines a sink task logs itself never go back into that sink (no feedback loops).

#include "access.h"
#include "net6.h"
#include <string.h>
#include <stdatomic.h>
#include <fcntl.h>
#include <errno.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/ringbuf.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "mdns.h"

#include "netlog.h"
#include "config.h"
#include "mqtt.h"

#define TAG "netlog"
#define RING_SIZE 2048 // per enabled sink
#define NL_LINE_MAX 256   // incl. NUL, longer lines are cut
#define HTTP_BATCH 1024
#define SSE_MAX 2

extern LogConfigStruct logCfg;
extern SysVarsStruct vars;

enum
{
    S_UDP,
    S_TCP,
    S_HTTP,
    S_MQTT,
    S_SSE,
    S_NUM
};

typedef struct
{
    const char *name;
    TaskFunction_t fn;
    uint32_t stack;
    RingbufHandle_t ring;
    TaskHandle_t task;
    atomic_int users;     // producers inside the ring right now
    volatile bool accept; // hook may push into ring
    volatile bool stop;   // task should leave
    volatile bool reconf; // params changed: reconnect
    bool want;            // config says enabled
    bool conn;            // connected / resolved
    uint32_t sent, drop;
    char err[40];
    char dest[128]; // host or URL / topic, copied under s_lock
    uint16_t port;
} sink_t;

static void udp_task(void *a);
static void tcp_task(void *a);
static void http_task(void *a);
static void mqtt_task(void *a);
static void sse_task(void *a);

static sink_t s_sink[S_NUM] = {
    [S_UDP] = {.name = "udp", .fn = udp_task, .stack = 2560},
    [S_TCP] = {.name = "tcp", .fn = tcp_task, .stack = 2560},
    [S_HTTP] = {.name = "http", .fn = http_task, .stack = 4096},
    [S_MQTT] = {.name = "mqtt", .fn = mqtt_task, .stack = 3072},
    [S_SSE] = {.name = "sse", .fn = sse_task, .stack = 3072},
};

static vprintf_like_t s_orig;
static volatile bool s_stdout = true, s_stdout_block;
static atomic_int s_active; // sinks accepting lines
static SemaphoreHandle_t s_lock;
static SemaphoreHandle_t s_sse_lock; // SSE client slots (sends may block up to the httpd send timeout)
static httpd_req_t *s_sse[SSE_MAX];

// ---------- producer (any task, never blocks) ----------

static int netlog_vprintf(const char *fmt, va_list ap)
{
    int ret = 0;
    if (s_stdout && !s_stdout_block && s_orig)
    {
        va_list c;
        va_copy(c, ap);
        ret = s_orig(fmt, c);
        va_end(c);
    }
    if (atomic_load(&s_active) == 0 || xPortInIsrContext())
    {
        return ret;
    }

    TaskHandle_t me = xTaskGetCurrentTaskHandle();
    bool in[S_NUM] = {0};
    int n_in = 0;
    for (int i = 0; i < S_NUM; i++)
    {
        sink_t *s = &s_sink[i];
        atomic_fetch_add(&s->users, 1);
        if (!s->accept || s->task == me)
        {
            atomic_fetch_sub(&s->users, 1);
            continue;
        }
        in[i] = true;
        n_in++;
    }
    // esp-mqtt's own task: keep its lines out of the MQTT sink
    if (in[S_MQTT] && strcmp(pcTaskGetName(NULL), "mqtt_task") == 0)
    {
        in[S_MQTT] = false;
        atomic_fetch_sub(&s_sink[S_MQTT].users, 1);
        n_in--;
    }
    if (n_in == 0)
    {
        return ret;
    }

    va_list c;
    va_copy(c, ap);
    int n = vsnprintf(NULL, 0, fmt, c);
    va_end(c);
    if (n > 0)
    {
        size_t len = n < NL_LINE_MAX ? (size_t)n + 1 : NL_LINE_MAX;
        void *p = NULL;
        int first = -1;
        for (int i = 0; i < S_NUM && first < 0; i++)
        {
            if (!in[i])
                continue;
            if (xRingbufferSendAcquire(s_sink[i].ring, &p, len, 0) == pdTRUE)
                first = i;
            else
                s_sink[i].drop++;
        }
        if (first >= 0)
        {
            char *line = p;
            va_copy(c, ap);
            vsnprintf(line, len, fmt, c);
            va_end(c);
            if ((size_t)n >= len && len > 1)
                line[len - 2] = '\n'; // cut line still ends with a newline
            for (int i = first + 1; i < S_NUM; i++)
            {
                if (in[i] && xRingbufferSend(s_sink[i].ring, line, len, 0) != pdTRUE)
                    s_sink[i].drop++;
            }
            xRingbufferSendComplete(s_sink[first].ring, p);
        }
    }
    for (int i = 0; i < S_NUM; i++)
    {
        if (in[i])
            atomic_fetch_sub(&s_sink[i].users, 1);
    }
    return ret;
}

// ---------- helpers for the sink tasks ----------

static bool net_up(void) { return net6_any_usable(); } // IPv4 or ULA/global IPv6

static void set_err(sink_t *s, const char *e)
{
    if (strcmp(s->err, e) != 0)
    {
        strlcpy(s->err, e, sizeof(s->err));
        if (e[0])
            ESP_LOGW(TAG, "%s: %s", s->name, e); // goes to the other sinks, never to this one
    }
}

// Removes ESC[..m colour codes and trailing CR/LF in place, returns new length.
static size_t clean_line(char *l)
{
    char *w = l;
    for (char *r = l; *r; r++)
    {
        if (*r == 0x1b && r[1] == '[')
        {
            r += 2;
            while (*r && !((*r >= 'A' && *r <= 'Z') || (*r >= 'a' && *r <= 'z')))
                r++;
            if (!*r)
                break;
            continue;
        }
        *w++ = *r;
    }
    while (w > l && (w[-1] == '\n' || w[-1] == '\r'))
        w--;
    *w = 0;
    return w - l;
}

// Sleeps up to ms; returns early when stop/reconf is requested.
static void nap(sink_t *s, int ms)
{
    while (ms > 0 && !s->stop && !s->reconf)
    {
        vTaskDelay(pdMS_TO_TICKS(ms < 200 ? ms : 200));
        ms -= 200;
    }
}

static char *next_line(sink_t *s, int wait_ms, size_t *len)
{
    size_t sz = 0;
    char *l = xRingbufferReceive(s->ring, &sz, pdMS_TO_TICKS(wait_ms));
    if (l)
    {
        l[sz ? sz - 1 : 0] = 0;
        *len = clean_line(l);
    }
    return l;
}

static void copy_params(sink_t *s, char *dest, size_t dsize, uint16_t *port)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(dest, s->dest, dsize);
    if (port)
        *port = s->port;
    s->reconf = false;
    xSemaphoreGive(s_lock);
}

// IPv4/IPv6 literal, DNS name (A/AAAA) or "<name>.local" via mDNS (A, then AAAA)
static bool resolve(const char *host, uint16_t port, struct sockaddr_storage *out, socklen_t *olen)
{
    if (!host[0])
        return false;
    if (net6_resolve(host, port, 0, out, olen) == 0)
        return true;
    size_t n = strlen(host);
    if (n > 6 && n < 70 && strcasecmp(host + n - 6, ".local") == 0)
    {
        char h[64], t[48];
        esp_ip4_addr_t a;
        esp_ip6_addr_t a6;
        strlcpy(h, host, MIN(sizeof(h), n - 5));
        if (mdns_query_a(h, 2000, &a) == ESP_OK)
            snprintf(t, sizeof(t), IPSTR, IP2STR(&a));
        else if (mdns_query_aaaa(h, 2000, &a6) == ESP_OK)
            snprintf(t, sizeof(t), IPV6STR, IPV62STR(a6));
        else
            return false;
        return net6_resolve(t, port, 0, out, olen) == 0;
    }
    return false;
}

static void start_task(sink_t *s);

// Called by a sink task when s->stop is seen. Returns true when the task must keep running
// (re-enabled meanwhile); otherwise frees the ring and deletes the calling task.
static bool leave(sink_t *s)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s->stop)
    {
        xSemaphoreGive(s_lock);
        return true;
    }
    s->accept = false;
    atomic_fetch_sub(&s_active, 1);
    xSemaphoreGive(s_lock);
    while (atomic_load(&s->users) > 0)
        vTaskDelay(1);
    vRingbufferDelete(s->ring);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s->ring = NULL;
    s->task = NULL;
    s->conn = false;
    s->err[0] = 0;
    if (s->want) // enabled again while leaving
        start_task(s);
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "%s stopped", s->name);
    vTaskDelete(NULL);
    return false;
}

// ---------- sinks ----------

static void udp_task(void *a)
{
    sink_t *s = a;
    char host[64];
    uint16_t port = 0;
    int sock = -1;
    struct sockaddr_storage to;
    socklen_t tolen = 0;
    for (;;)
    {
        if (s->stop)
        {
            if (sock >= 0)
                close(sock), sock = -1;
            s->conn = false;
            if (!leave(s))
                break;
        }
        if (s->reconf || sock < 0 || !s->conn)
        {
            if (sock >= 0)
                close(sock), sock = -1;
            s->conn = false;
            copy_params(s, host, sizeof(host), &port);
            if (!net_up())
            {
                nap(s, 1000);
                continue;
            }
            if (!resolve(host, port, &to, &tolen))
            {
                set_err(s, "cannot resolve host");
                nap(s, 10000);
                continue;
            }
            sock = socket(to.ss_family, SOCK_DGRAM, IPPROTO_UDP);
            int on = 1;
            setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
            s->conn = sock >= 0;
            set_err(s, s->conn ? "" : "socket failed");
            if (!s->conn)
            {
                nap(s, 5000);
                continue;
            }
        }
        size_t len;
        char *l = next_line(s, 500, &len);
        if (!l)
            continue;
        l[len++] = '\n';
        // a burst right after link-up hits the ARP queue / pbuf pool: back off and retry a few times
        int tries = 0;
        while (sendto(sock, l, len, 0, (struct sockaddr *)&to, tolen) != (int)len && ++tries < 5)
            vTaskDelay(pdMS_TO_TICKS(20 * tries));
        if (tries < 5)
            s->sent++;
        else
            s->drop++;
        vRingbufferReturnItem(s->ring, l);
    }
}

static int tcp_connect(const struct sockaddr_storage *sa, socklen_t salen)
{
    int sock = socket(sa->ss_family, SOCK_STREAM, IPPROTO_TCP);
    if (sock < 0)
        return -1;
    int fl = fcntl(sock, F_GETFL, 0);
    fcntl(sock, F_SETFL, fl | O_NONBLOCK);
    int r = connect(sock, (const struct sockaddr *)sa, salen);
    if (r != 0 && errno == EINPROGRESS)
    {
        fd_set w;
        FD_ZERO(&w);
        FD_SET(sock, &w);
        struct timeval tv = {.tv_sec = 3};
        int e = 0;
        socklen_t el = sizeof(e);
        r = (select(sock + 1, NULL, &w, NULL, &tv) == 1 &&
             getsockopt(sock, SOL_SOCKET, SO_ERROR, &e, &el) == 0 && e == 0)
                ? 0
                : -1;
    }
    if (r != 0)
    {
        close(sock);
        return -1;
    }
    fcntl(sock, F_SETFL, fl & ~O_NONBLOCK);
    struct timeval tv = {.tv_sec = 2};
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    int on = 1;
    setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));
    return sock;
}

static void tcp_task(void *a)
{
    sink_t *s = a;
    char host[64];
    uint16_t port = 0;
    int sock = -1, backoff = 1000;
    for (;;)
    {
        if (s->stop)
        {
            if (sock >= 0)
                close(sock), sock = -1;
            s->conn = false;
            if (!leave(s))
                break;
        }
        if (s->reconf && sock >= 0)
            close(sock), sock = -1, s->conn = false;
        if (sock < 0)
        {
            copy_params(s, host, sizeof(host), &port);
            if (!net_up())
            {
                nap(s, 1000);
                continue;
            }
            struct sockaddr_storage sa;
            socklen_t salen = 0;
            if (!resolve(host, port, &sa, &salen))
                set_err(s, "cannot resolve host");
            else if ((sock = tcp_connect(&sa, salen)) < 0)
                set_err(s, "connect failed");
            if (sock < 0)
            {
                nap(s, backoff);
                backoff = MIN(backoff * 2, 30000);
                continue;
            }
            backoff = 1000;
            s->conn = true;
            set_err(s, "");
            ESP_LOGI(TAG, "tcp up %s:%d", host, port);
        }
        size_t len;
        char *l = next_line(s, 500, &len);
        if (!l)
        {
            char b;
            int r = recv(sock, &b, 1, MSG_DONTWAIT); // peer closed while idle?
            if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK))
            {
                close(sock), sock = -1, s->conn = false;
                set_err(s, "closed by peer");
            }
            continue;
        }
        l[len++] = '\n';
        if (send(sock, l, len, 0) == (int)len)
            s->sent++;
        else
        {
            s->drop++;
            close(sock), sock = -1, s->conn = false;
            set_err(s, "send failed");
        }
        vRingbufferReturnItem(s->ring, l);
    }
}

static void http_task(void *a)
{
    sink_t *s = a;
    char url[128];
    esp_http_client_handle_t hc = NULL;
    char *body = NULL;
    int backoff = 1000;
    for (;;)
    {
        if (s->stop)
        {
            if (hc)
                esp_http_client_cleanup(hc), hc = NULL;
            free(body), body = NULL;
            if (!leave(s))
                break;
            continue;
        }
        if (!body && !(body = malloc(HTTP_BATCH)))
        {
            set_err(s, "no memory");
            nap(s, 5000);
            continue;
        }
        if (s->reconf && hc)
            esp_http_client_cleanup(hc), hc = NULL;
        if (!hc)
        {
            copy_params(s, url, sizeof(url), NULL);
            if (strncasecmp(url, "http://", 7) != 0)
            {
                set_err(s, "only http:// URLs");
                nap(s, 10000);
                continue;
            }
            esp_http_client_config_t cfg = {
                .url = url,
                .method = HTTP_METHOD_POST,
                .timeout_ms = 3000,
                .keep_alive_enable = true,
                .buffer_size = 512,
                .buffer_size_tx = 512,
            };
            hc = esp_http_client_init(&cfg);
            if (!hc)
            {
                set_err(s, "bad url");
                nap(s, 10000);
                continue;
            }
            esp_http_client_set_header(hc, "Content-Type", "text/plain");
        }
        if (!net_up())
        {
            nap(s, 1000);
            continue;
        }
        // batch: first line waits, then collect for up to 1 s or until the buffer is full
        size_t used = 0, len;
        int lines = 0;
        int64_t t0 = 0;
        while (used + NL_LINE_MAX < HTTP_BATCH) // a line (max NL_LINE_MAX - 1 + LF) always fits
        {
            int wait = lines ? (int)(1000 - (esp_timer_get_time() - t0) / 1000) : 500;
            if (wait <= 0)
                break;
            char *l = next_line(s, wait, &len);
            if (!l)
                break;
            memcpy(body + used, l, len);
            used += len;
            body[used++] = '\n';
            vRingbufferReturnItem(s->ring, l);
            if (!lines++)
                t0 = esp_timer_get_time();
        }
        if (!lines)
            continue;
        esp_http_client_set_post_field(hc, body, used);
        esp_err_t e = esp_http_client_perform(hc);
        int st = e == ESP_OK ? esp_http_client_get_status_code(hc) : 0;
        if (st >= 200 && st < 300)
        {
            s->sent += lines;
            s->conn = true;
            set_err(s, "");
            backoff = 1000;
        }
        else
        {
            s->drop += lines;
            s->conn = false;
            char m[40];
            if (st)
                snprintf(m, sizeof(m), "HTTP status %d", st);
            else
                snprintf(m, sizeof(m), "post failed: %s", esp_err_to_name(e));
            set_err(s, m);
            esp_http_client_cleanup(hc), hc = NULL; // fresh connection next time
            nap(s, backoff);
            backoff = MIN(backoff * 2, 30000);
        }
    }
}

static void mqtt_task(void *a)
{
    sink_t *s = a;
    char topic[72];
    copy_params(s, topic, sizeof(topic), NULL);
    for (;;)
    {
        if (s->stop && !leave(s))
            break;
        if (s->reconf)
            copy_params(s, topic, sizeof(topic), NULL);
        if (!mqtt_log_ready())
        {
            s->conn = false;
            set_err(s, "MQTT not connected");
            nap(s, 1000); // keep the backlog in the ring meanwhile
            continue;
        }
        s->conn = true;
        set_err(s, "");
        size_t len;
        char *l = next_line(s, 500, &len);
        if (!l)
            continue;
        if (mqtt_publish_log(topic, l, len))
            s->sent++;
        else
            s->drop++;
        vRingbufferReturnItem(s->ring, l);
    }
}

static int sse_count(void)
{
    int n = 0;
    for (int i = 0; i < SSE_MAX; i++)
        n += s_sse[i] != NULL;
    return n;
}

// s_sse_lock held
static void sse_close(int i, bool graceful)
{
    if (graceful)
        httpd_resp_send_chunk(s_sse[i], NULL, 0);
    httpd_req_async_handler_complete(s_sse[i]);
    s_sse[i] = NULL;
}

static void sse_send_all(const char *buf, size_t len)
{
    xSemaphoreTake(s_sse_lock, portMAX_DELAY);
    for (int i = 0; i < SSE_MAX; i++)
    {
        if (s_sse[i] && httpd_resp_send_chunk(s_sse[i], buf, len) != ESP_OK)
            sse_close(i, false);
    }
    xSemaphoreGive(s_sse_lock);
}

static void sse_task(void *a)
{
    sink_t *s = a;
    char *buf = NULL;
    int64_t last = esp_timer_get_time();
    for (;;)
    {
        if (s->stop)
        {
            xSemaphoreTake(s_sse_lock, portMAX_DELAY);
            for (int i = 0; i < SSE_MAX; i++)
            {
                if (s_sse[i])
                    sse_close(i, true);
            }
            xSemaphoreGive(s_sse_lock);
            free(buf), buf = NULL;
            if (!leave(s))
                break;
            continue;
        }
        if (!buf && !(buf = malloc(HTTP_BATCH)))
        {
            set_err(s, "no memory");
            nap(s, 5000);
            continue;
        }
        s->conn = sse_count() > 0;
        size_t used = 0, len;
        int lines = 0;
        char *l;
        while (used < HTTP_BATCH - NL_LINE_MAX - 16 && (l = next_line(s, lines ? 50 : 500, &len)) != NULL)
        {
            if (s->conn)
            {
                for (char *p = l; *p; p++)
                    if (*p == '\n' || *p == '\r')
                        *p = ' ';
                used += snprintf(buf + used, HTTP_BATCH - used, "data: %s\n\n", l);
                lines++;
            }
            vRingbufferReturnItem(s->ring, l); // no client: lines are discarded, not counted
        }
        if (!s->conn)
            continue;
        if (!lines && esp_timer_get_time() - last > 15000000)
        {
            sse_send_all(": ping\n\n", 8); // detects gone clients
            last = esp_timer_get_time();
        }
        if (lines)
        {
            sse_send_all(buf, used);
            s->sent += lines;
            last = esp_timer_get_time();
        }
    }
}

static esp_err_t sse_handler(httpd_req_t *req)
{
    bool on = s_sink[S_SSE].task && !s_sink[S_SSE].stop;
    xSemaphoreTake(s_sse_lock, portMAX_DELAY);
    int slot = -1;
    for (int i = 0; i < SSE_MAX && slot < 0; i++)
        slot = s_sse[i] ? -1 : i;
    xSemaphoreGive(s_sse_lock);
    if (!on)
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "SSE log sink disabled");
    if (slot < 0)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "too many log clients");
    httpd_req_t *copy = NULL;
    if (httpd_req_async_handler_begin(req, &copy) != ESP_OK)
        return ESP_FAIL;
    httpd_resp_set_type(copy, "text/event-stream");
    httpd_resp_set_hdr(copy, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(copy, "Access-Control-Allow-Origin", "*");
    static const char hello[] = "retry: 3000\n: connected\n\n";
    if (httpd_resp_send_chunk(copy, hello, sizeof(hello) - 1) != ESP_OK)
    {
        httpd_req_async_handler_complete(copy);
        return ESP_OK;
    }
    xSemaphoreTake(s_sse_lock, portMAX_DELAY);
    if (s_sse[slot] == NULL && s_sink[S_SSE].task && !s_sink[S_SSE].stop)
        s_sse[slot] = copy, copy = NULL;
    xSemaphoreGive(s_sse_lock);
    if (copy)
        httpd_req_async_handler_complete(copy);
    else
        ESP_LOGI(TAG, "sse client %d up", slot);
    return ESP_OK;
}

static const httpd_uri_t sse_uri = {.uri = "/log-stream", .method = HTTP_GET, .handler = sse_handler};

esp_err_t netlog_register(httpd_handle_t server)
{
    return access_register(server, &sse_uri);
}

// ---------- control ----------

// s_lock held
static void start_task(sink_t *s)
{
    s->ring = xRingbufferCreate(RING_SIZE, RINGBUF_TYPE_NOSPLIT);
    if (!s->ring)
    {
        strlcpy(s->err, "no memory", sizeof(s->err));
        return;
    }
    s->stop = false;
    s->reconf = false;
    s->err[0] = 0;
    char name[16];
    snprintf(name, sizeof(name), "log_%s", s->name);
    if (xTaskCreate(s->fn, name, s->stack, s, 3, &s->task) != pdPASS)
    {
        vRingbufferDelete(s->ring);
        s->ring = NULL;
        s->task = NULL;
        strlcpy(s->err, "no memory", sizeof(s->err));
        return;
    }
    atomic_thread_fence(memory_order_seq_cst); // ring/task visible before accept
    s->accept = true;
    atomic_fetch_add(&s_active, 1);
}

static void set_sink(int i, bool want, const char *dest, uint16_t port)
{
    sink_t *s = &s_sink[i];
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = strcmp(s->dest, dest) != 0 || s->port != port;
    strlcpy(s->dest, dest, sizeof(s->dest));
    s->port = port;
    s->want = want;
    if (want && !s->task)
    {
        start_task(s);
        if (s->task)
            ESP_LOGI(TAG, "%s started (%s%s%.0d)", s->name, dest, port ? ":" : "", port);
    }
    else if (want && s->task)
    {
        s->stop = false;
        if (changed)
            s->reconf = true;
    }
    else if (!want && s->task)
        s->stop = true;
    if (!want)
        s->err[0] = 0;
    xSemaphoreGive(s_lock);
}

void netlog_apply(void)
{
    static const esp_log_level_t lv[] = {ESP_LOG_NONE, ESP_LOG_ERROR, ESP_LOG_WARN, ESP_LOG_INFO, ESP_LOG_DEBUG, ESP_LOG_VERBOSE};
    esp_log_level_set("*", lv[logCfg.level <= 5 ? logCfg.level : 3]);
    s_stdout = logCfg.stdoutEn;

    char topic[72];
    if (logCfg.mqttTopic[0])
        strlcpy(topic, logCfg.mqttTopic, sizeof(topic));
    else
        snprintf(topic, sizeof(topic), "%s/log", mqtt_base_topic());

    set_sink(S_UDP, logCfg.udpEn, logCfg.udpHost, logCfg.udpPort);
    set_sink(S_TCP, logCfg.tcpEn && logCfg.tcpHost[0], logCfg.tcpHost, logCfg.tcpPort);
    set_sink(S_HTTP, logCfg.httpEn && logCfg.httpUrl[0], logCfg.httpUrl, 0);
    set_sink(S_MQTT, logCfg.mqttEn, topic, 0);
    set_sink(S_SSE, logCfg.sseEn, "", 0);
}

void netlog_stdout_block(bool on) { s_stdout_block = on; }

void netlog_init(void)
{
    if (!s_lock)
    {
        s_lock = xSemaphoreCreateMutex();
        s_sse_lock = xSemaphoreCreateMutex();
        vprintf_like_t prev = esp_log_set_vprintf(netlog_vprintf);
        if (prev != netlog_vprintf)
            s_orig = prev ? prev : vprintf;
    }
    netlog_apply();
}

void netlog_summary(int *on, int *bad)
{
    *on = *bad = 0;
    for (int i = 0; i < S_NUM; i++)
    {
        if (i == S_SSE || !s_sink[i].task)
            continue;
        (*on)++;
        if (s_sink[i].err[0])
            (*bad)++;
    }
}

cJSON *netlog_status(void)
{
    cJSON *o = cJSON_CreateObject();
    for (int i = 0; i < S_NUM; i++)
    {
        sink_t *s = &s_sink[i];
        cJSON *j = cJSON_AddObjectToObject(o, s->name);
        cJSON_AddBoolToObject(j, "on", s->task != NULL);
        cJSON_AddNumberToObject(j, "sent", s->sent);
        cJSON_AddNumberToObject(j, "drop", s->drop);
        char e[sizeof(s->err)];
        strlcpy(e, s->err, sizeof(e));
        cJSON_AddStringToObject(j, "err", e);
        if (i == S_SSE)
            cJSON_AddNumberToObject(j, "clients", sse_count());
        else
            cJSON_AddBoolToObject(j, "conn", s->conn);
    }
    cJSON_AddNumberToObject(o, "heapFree", heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(o, "psramFree", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    return o;
}
