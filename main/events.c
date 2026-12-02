#include "access.h"
#include "esp_heap_caps.h"
#include "events.h"
#include "config.h"
#include "cJSON.h"

#define TAG "events"
#define MAX_SSE 3

extern cJSON *getRootData(bool update_only);

typedef struct
{
    httpd_req_t *req;
    bool full; // needs the complete snapshot first
} sse_t;

static sse_t s_c[MAX_SSE];
static SemaphoreHandle_t s_lock;
static cJSON *s_last;
static TaskHandle_t s_task;

int events_clients(void)
{
    int n = 0;
    for (int i = 0; i < MAX_SSE; i++)
        n += s_c[i].req != NULL;
    return n;
}

static void drop(int i)
{
    ESP_LOGI(TAG, "client %d gone", i);
    httpd_req_async_handler_complete(s_c[i].req);
    s_c[i].req = NULL;
}

static void send_to(int i, const char *buf, size_t len)
{
    if (httpd_resp_send_chunk(s_c[i].req, buf, len) != ESP_OK)
        drop(i);
}

void events_send(const char *event, const char *data)
{
    if (!s_lock)
        return;
    char *buf = NULL;
    int len = asprintf(&buf, "event: %s\ndata: %s\n\n", event, data);
    if (len <= 0)
        return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < MAX_SSE; i++)
        if (s_c[i].req)
            send_to(i, buf, len);
    xSemaphoreGive(s_lock);
    free(buf);
}

static void append_pair(char **buf, size_t *len, const char *key, const cJSON *val)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddItemReferenceToObject(o, key, (cJSON *)val);
    char *js = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (!js)
        return;
    char *add = NULL;
    int n = asprintf(&add, "event: root_update\ndata: %s\n\n", js);
    free(js);
    if (n > 0)
    {
        char *nb = realloc(*buf, *len + n + 1);
        if (!nb)
        {
            ESP_LOGW(TAG, "realloc %u failed, free=%u max=%u", (unsigned)(*len + n + 1),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
            free(add);
            return;
        }
        *buf = nb;
        memcpy(*buf + *len, add, n + 1);
        *len += n;
    }
    free(add);
}

static const char FINISH[] = "event: root_update\ndata: finish\n\n";

static void add_finish(char **buf, size_t *len)
{
    if (!*buf)
        return;
    char *nb = realloc(*buf, *len + sizeof(FINISH));
    if (!nb)
    {
        /* OOM: drop the partial payload instead of writing through NULL (crashed with StoreProhibited at 0x<len>) */
        free(*buf);
        *buf = NULL;
        *len = 0;
        ESP_LOGW(TAG, "finish realloc failed, free=%u max=%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        return;
    }
    *buf = nb;
    memcpy(*buf + *len, FINISH, sizeof(FINISH));
    *len += sizeof(FINISH) - 1;
}

static void events_task(void *arg)
{
    for (;;)
    {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (events_clients() == 0)
        {
            if (s_last)
            {
                cJSON_Delete(s_last);
                s_last = NULL;
            }
            continue;
        }
        /* who needs what: new clients get the full state once, the others only changes */
        bool need_full = false, need_diff = false;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        for (int i = 0; i < MAX_SSE; i++)
        {
            if (!s_c[i].req)
                continue;
            if (s_c[i].full)
                need_full = true;
            else
                need_diff = true;
        }
        xSemaphoreGive(s_lock);

        /* low memory: skip this tick instead of fragmenting/crashing the heap further */
        if (heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < 12 * 1024)
        {
            ESP_LOGW(TAG, "low memory, skip tick");
            continue;
        }

        cJSON *cur = getRootData(true);
        if (!cur)
            continue;

        char *diff = NULL, *full = NULL;
        size_t dl = 0, fl = 0;
        for (cJSON *it = cur->child; it; it = it->next)
        {
            if (need_full)
                append_pair(&full, &fl, it->string, it);
            if (need_diff)
            {
                cJSON *old = s_last ? cJSON_GetObjectItem(s_last, it->string) : NULL;
                if (!old || !cJSON_Compare(old, it, true))
                    append_pair(&diff, &dl, it->string, it);
            }
        }
        if (need_full)
            add_finish(&full, &fl);
        if (need_diff)
            add_finish(&diff, &dl);

        xSemaphoreTake(s_lock, portMAX_DELAY);
        for (int i = 0; i < MAX_SSE; i++)
        {
            if (!s_c[i].req)
                continue;
            if (s_c[i].full)
            {
                if (!full)
                    continue; /* OOM: keep the full flag, retry next tick */
                s_c[i].full = false;
                send_to(i, full, fl);
            }
            else if (diff)
            {
                send_to(i, diff, dl);
            }
            else
            {
                send_to(i, ": ping\n\n", 8);
            }
        }
        xSemaphoreGive(s_lock);

        free(full);
        free(diff);
        cJSON_Delete(s_last);
        s_last = cur;
    }
}

static esp_err_t events_handler(httpd_req_t *req)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int slot = -1;
    for (int i = 0; i < MAX_SSE && slot < 0; i++)
        slot = s_c[i].req ? -1 : i;
    xSemaphoreGive(s_lock);
    if (slot < 0)
    {
        ESP_LOGW(TAG, "too many clients");
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "too many event clients");
    }
    httpd_req_t *copy = NULL;
    if (httpd_req_async_handler_begin(req, &copy) != ESP_OK)
        return ESP_FAIL;
    httpd_resp_set_type(copy, "text/event-stream");
    httpd_resp_set_hdr(copy, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(copy, "Access-Control-Allow-Origin", "*");
    static const char hello[] = "retry: 2000\n: connected\n\n";
    if (httpd_resp_send_chunk(copy, hello, sizeof(hello) - 1) != ESP_OK)
    {
        httpd_req_async_handler_complete(copy);
        return ESP_OK;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_c[slot].req = copy;
    s_c[slot].full = true;
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "client %d connected", slot);
    return ESP_OK;
}

static httpd_uri_t events_uri = {.uri = "/events", .method = HTTP_GET, .handler = events_handler};

esp_err_t events_register(httpd_handle_t server)
{
    if (!s_lock)
        s_lock = xSemaphoreCreateMutex();
    if (!s_task)
        xTaskCreate(events_task, "events", 4096, NULL, 4, &s_task);
    return access_register(server, &events_uri);
}
