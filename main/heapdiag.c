#include "heapdiag.h"

#if CONFIG_XZG_HEAPDIAG
#include <stdlib.h>
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define CAP_INT (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#define STEP_MAX 32

static struct
{
    const char *label;
    uint32_t free, block;
} s_step[STEP_MAX];
static int s_n;

void heapdiag_step(const char *label)
{
    if (s_n < STEP_MAX)
    {
        s_step[s_n].label = label;
        s_step[s_n].free = heap_caps_get_free_size(CAP_INT);
        s_step[s_n].block = heap_caps_get_largest_free_block(CAP_INT);
        s_n++;
    }
}

static void add_caps(cJSON *o, const char *name, uint32_t caps)
{
    multi_heap_info_t i;
    heap_caps_get_info(&i, caps);
    cJSON *c = cJSON_AddObjectToObject(o, name);
    cJSON_AddNumberToObject(c, "total", heap_caps_get_total_size(caps));
    cJSON_AddNumberToObject(c, "free", i.total_free_bytes);
    cJSON_AddNumberToObject(c, "min", i.minimum_free_bytes);
    cJSON_AddNumberToObject(c, "block", i.largest_free_block);
}

cJSON *heapdiag_json(void)
{
    cJSON *o = cJSON_CreateObject();
    add_caps(o, "internal", CAP_INT);
    add_caps(o, "dma", MALLOC_CAP_DMA);
    add_caps(o, "psram", MALLOC_CAP_SPIRAM);
    cJSON *st = cJSON_AddArrayToObject(o, "steps");
    for (int i = 0; i < s_n; i++)
    {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "step", s_step[i].label);
        cJSON_AddNumberToObject(e, "free", s_step[i].free);
        cJSON_AddNumberToObject(e, "block", s_step[i].block);
        cJSON_AddItemToArray(st, e);
    }
    UBaseType_t n = uxTaskGetNumberOfTasks() + 4;
    TaskStatus_t *t = malloc(n * sizeof(*t));
    if (t)
    {
        n = uxTaskGetSystemState(t, n, NULL);
        cJSON *ta = cJSON_AddArrayToObject(o, "tasks");
        for (UBaseType_t i = 0; i < n; i++)
        {
            cJSON *e = cJSON_CreateObject();
            cJSON_AddStringToObject(e, "name", t[i].pcTaskName);
            cJSON_AddNumberToObject(e, "unused", t[i].usStackHighWaterMark); // bytes never used
            cJSON_AddItemToArray(ta, e);
        }
        free(t);
    }
    return o;
}
#endif
