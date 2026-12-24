#include "heapdiag.h"

#if CONFIG_XZG_HEAPDIAG
#include <stdlib.h>
#include <string.h>
#include "esp_debug_helpers.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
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

// ---- lowest point: which larger blocks were in use then. Called for every allocation, so no malloc / log in here.
#define BLK_MIN 1000
#define BLK_MAX 96
#define LOW_STEP 1024 // a new record only when the minimum falls by this much
#define PCS 8
typedef struct { void *p; uint32_t size, ms; char task[12]; } blk_t;
static blk_t s_live[BLK_MAX], s_snap[BLK_MAX];
static struct { uint32_t free, size, ms, pc[PCS]; char task[12]; } s_low[12]; // the last records
static uint32_t s_lowest = UINT32_MAX, s_nlow;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static void task_name(char out[12])
{
    const char *n = xPortInIsrContext() ? "isr" : pcTaskGetName(NULL);
    strlcpy(out, n, 12);
}

void esp_heap_trace_alloc_hook(void *ptr, size_t size, uint32_t caps)
{
    if (!ptr || !esp_ptr_internal(ptr) || xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED) // before: not all RAM is in the heap yet
        return;
    uint32_t f = heap_caps_get_free_size(CAP_INT), ms = (uint32_t)(esp_timer_get_time() / 1000);
    if (size < BLK_MIN && f + LOW_STEP > s_lowest)
        return;
    portENTER_CRITICAL_SAFE(&s_mux);
    if (size >= BLK_MIN)
        for (int i = 0; i < BLK_MAX; i++)
            if (!s_live[i].p)
            {
                s_live[i].p = ptr;
                s_live[i].size = size;
                s_live[i].ms = ms;
                task_name(s_live[i].task);
                break;
            }
    if (f + LOW_STEP <= s_lowest)
    {
        s_lowest = f;
        int k = s_nlow++ % (sizeof(s_low) / sizeof(s_low[0]));
        s_low[k].free = f;
        s_low[k].size = size;
        s_low[k].ms = ms;
        task_name(s_low[k].task);
        memset(s_low[k].pc, 0, sizeof(s_low[k].pc));
#if CONFIG_IDF_TARGET_ARCH_XTENSA
        esp_backtrace_frame_t fr = {0};
        esp_backtrace_get_start(&fr.pc, &fr.sp, &fr.next_pc);
        for (int i = 0; i < PCS && fr.next_pc && esp_backtrace_get_next_frame(&fr); i++)
            s_low[k].pc[i] = (fr.pc & 0x3fffffff) | 0x40000000;
#endif
        memcpy(s_snap, s_live, sizeof(s_snap));
    }
    portEXIT_CRITICAL_SAFE(&s_mux);
}

void esp_heap_trace_free_hook(void *ptr)
{
    if (!ptr)
        return;
    portENTER_CRITICAL_SAFE(&s_mux);
    for (int i = 0; i < BLK_MAX; i++)
        if (s_live[i].p == ptr)
            s_live[i].p = NULL;
    portEXIT_CRITICAL_SAFE(&s_mux);
}

static void add_low(cJSON *o)
{
    const uint32_t cap = sizeof(s_low) / sizeof(s_low[0]);
    char pcs[PCS * 11 + 1];
    cJSON *a = cJSON_AddArrayToObject(o, "low");
    for (uint32_t i = s_nlow > cap ? s_nlow - cap : 0; i < s_nlow; i++)
    {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddNumberToObject(e, "free", s_low[i % cap].free);
        cJSON_AddNumberToObject(e, "ms", s_low[i % cap].ms);
        cJSON_AddStringToObject(e, "task", s_low[i % cap].task);
        cJSON_AddNumberToObject(e, "size", s_low[i % cap].size);
        for (int k = 0, n = 0; k < PCS; k++)
            n += snprintf(pcs + n, sizeof(pcs) - n, "%s0x%08lx", k ? " " : "", (unsigned long)s_low[i % cap].pc[k]);
        cJSON_AddStringToObject(e, "pc", pcs); // xtensa-esp32-elf-addr2line -pfiaC -e build/XZG_esp-idf.elf <pc>
        cJSON_AddItemToArray(a, e);
    }
    a = cJSON_AddArrayToObject(o, "held"); // blocks in use at the lowest point
    for (int i = 0; i < BLK_MAX; i++)
        if (s_snap[i].p)
        {
            cJSON *e = cJSON_CreateObject();
            cJSON_AddStringToObject(e, "task", s_snap[i].task);
            cJSON_AddNumberToObject(e, "size", s_snap[i].size);
            cJSON_AddNumberToObject(e, "ms", s_snap[i].ms);
            cJSON_AddItemToArray(a, e);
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
    add_low(o);
    return o;
}
#endif
