// ESP-IDF implementation of core/zb_port.h
#include "zb_port.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"

uint32_t zb_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
uint32_t zb_unix(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec > 1600000000 ? (uint32_t)tv.tv_sec : 0;
}
void zb_sleep(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms ? ms : 1)); }
uint32_t zb_rand(void) { return esp_random(); }
zb_sem_t *zb_sem_new(void) { return (zb_sem_t *)xSemaphoreCreateBinary(); }
bool zb_sem_take(zb_sem_t *s, uint32_t ms) { return xSemaphoreTake((SemaphoreHandle_t)s, pdMS_TO_TICKS(ms)) == pdTRUE; }
void zb_sem_give(zb_sem_t *s) { xSemaphoreGive((SemaphoreHandle_t)s); }
void zb_sem_reset(zb_sem_t *s) { xSemaphoreTake((SemaphoreHandle_t)s, 0); }
zb_mutex_t *zb_mutex_new(void) { return (zb_mutex_t *)xSemaphoreCreateMutex(); }
void zb_mutex_lock(zb_mutex_t *m) { xSemaphoreTake((SemaphoreHandle_t)m, portMAX_DELAY); }
void zb_mutex_unlock(zb_mutex_t *m) { xSemaphoreGive((SemaphoreHandle_t)m); }
zb_queue_t *zb_queue_new(size_t item, size_t depth) { return (zb_queue_t *)xQueueCreate(depth, item); }
bool zb_queue_send(zb_queue_t *q, const void *item, uint32_t ms) { return xQueueSend((QueueHandle_t)q, item, pdMS_TO_TICKS(ms)) == pdTRUE; }
bool zb_queue_recv(zb_queue_t *q, void *item, uint32_t ms) { return xQueueReceive((QueueHandle_t)q, item, pdMS_TO_TICKS(ms)) == pdTRUE; }
bool zb_task(const char *name, void (*fn)(void *), void *arg, uint32_t stack, int prio)
{
    return xTaskCreate(fn, name, stack, arg, prio, NULL) == pdPASS;
}
void zb_task_exit(void) { vTaskDelete(NULL); }
void *zb_malloc(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    return p ? p : malloc(n);
}
void *zb_calloc(size_t n, size_t s)
{
    void *p = heap_caps_calloc(n, s, MALLOC_CAP_SPIRAM);
    return p ? p : calloc(n, s);
}
void zb_free(void *p) { free(p); }

#define ZB_NVS_NS "xzg_zb"
bool zb_kv_get(const char *key, void *buf, size_t len)
{
    nvs_handle_t h;
    if (nvs_open(ZB_NVS_NS, NVS_READONLY, &h) != ESP_OK)
        return false;
    size_t l = len;
    esp_err_t e = nvs_get_blob(h, key, buf, &l);
    nvs_close(h);
    return e == ESP_OK && l == len;
}
bool zb_kv_set(const char *key, const void *buf, size_t len)
{
    nvs_handle_t h;
    if (nvs_open(ZB_NVS_NS, NVS_READWRITE, &h) != ESP_OK)
        return false;
    esp_err_t e = nvs_set_blob(h, key, buf, len);
    if (e == ESP_OK)
        e = nvs_commit(h);
    nvs_close(h);
    return e == ESP_OK;
}
static const char *s_root = "/zigbee";
void zb_port_set_root(const char *r) { s_root = r ? r : "/zigbee"; } // r must stay valid (string literal / static)
const char *zb_fs_root(void) { return s_root; }

void zb_log(char lvl, const char *tag, const char *fmt, ...)
{
    char b[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    switch (lvl) {
    case 'E': ESP_LOGE(tag, "%s", b); break;
    case 'W': ESP_LOGW(tag, "%s", b); break;
    case 'I': ESP_LOGI(tag, "%s", b); break;
    default: ESP_LOGD(tag, "%s", b); break;
    }
}
