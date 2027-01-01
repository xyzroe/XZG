#include "bootgate.h"
#include <stdint.h>
#include <string.h>
#include "ble_glue.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "fwupdate.h"
#include "i18n_dl.h"
#include "net6.h"
#include "sdkconfig.h"
#include "utils/bootgate_logic.h"
#include "xzg_ble.h"
#if CONFIG_XZG_ZIGBEE
#include "zigbee_glue.h"
#endif

static const char *TAG = "bootgate";
static volatile bool s_open;
static volatile int s_tls_running;
static SemaphoreHandle_t s_tls;
static bool s_ble_paused; // this TLS session paused BLE (guarded by s_tls)

void bootgate_heap(const char *step)
{
    ESP_LOGI(TAG, "%s free=%u block=%u min=%u", step,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}

bool bootgate_open(void) { return s_open; }

void bootgate_tls_begin(const char *what)
{
    if (!s_tls)
        s_tls = xSemaphoreCreateMutex(); // first caller: app_main created it already (bootgate_start), so no race
    if (s_tls)
        xSemaphoreTake(s_tls, portMAX_DELAY);
    s_tls_running++;
    char step[48];
    snprintf(step, sizeof(step), "tls %s begin", what);
    bootgate_heap(step);
    // short of heap (no PSRAM, BLE on): pause BLE for the session; it starts again in bootgate_tls_end() or by itself
    // after BOOTGATE_BLE_PAUSE_MAX_MS. INVALID_STATE = BLE does not run: nothing to resume
    const uint32_t f = heap_caps_get_free_size(MALLOC_CAP_8BIT), b = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    s_ble_paused = false;
    if (bootgate_ble_pause_wanted(ble_glue_needs_stack() && bootgate_open(),
                                  heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0, bootgate_ble_pause_always(what), f, b))
    {
        const esp_err_t e = xzg_ble_pause(BOOTGATE_BLE_PAUSE_MAX_MS, 5000);
        s_ble_paused = e == ESP_OK || e == ESP_ERR_TIMEOUT; // a timeout still holds a pause request
        ESP_LOGW(TAG, "tls %s: BLE pause %s (8-bit free %u block %u)", what, esp_err_to_name(e), (unsigned)f, (unsigned)b);
        if (e == ESP_OK)
            bootgate_heap("ble paused");
    }
}

void bootgate_tls_end(const char *what)
{
    char step[48];
    snprintf(step, sizeof(step), "tls %s end", what);
    bootgate_heap(step);
    if (s_ble_paused)
    {
        s_ble_paused = false;
        xzg_ble_resume();
        ESP_LOGI(TAG, "tls %s: BLE resumed", what);
    }
    s_tls_running--;
    if (s_tls)
        xSemaphoreGive(s_tls);
}

static bool ble_deferred(void) { return ble_glue_needs_stack(); }

static bool zb_deferred(void)
{
#if CONFIG_XZG_ZIGBEE
    return zigbee_glue_line() != 0;
#else
    return false;
#endif
}

static void start_services(bootgate_why_t why)
{
    ESP_LOGW(TAG, "open: %s after %lld s", bootgate_why_str(why), (long long)(esp_timer_get_time() / 1000000));
    bootgate_heap("open");
    if (ble_deferred())
    {
        ble_glue_start();
        ble_glue_mdns(); // net_mdns_start() ran before the proxy existed; no-op when mDNS is not up
        bootgate_heap("ble started");
    }
#if CONFIG_XZG_ZIGBEE
    if (zb_deferred())
    {
        zigbee_glue_start();
        bootgate_heap("zigbee started");
    }
#endif
    s_open = true;
}

static void task(void *arg)
{
    bool net_seen = false;
    for (;;)
    {
        int64_t up = esp_timer_get_time() / 1000000;
        net_seen = net_seen || net6_netif_usable(esp_netif_get_default_netif());
        bool pending = fwu_boot_tls_pending() || i18n_boot_pending();
        bootgate_why_t why = bootgate_decide(up, true, net_seen, pending, s_tls_running > 0);
        if (why != BG_WAIT)
        {
            start_services(why);
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    vTaskDelete(NULL);
}

void bootgate_start(void)
{
    if (!s_tls)
        s_tls = xSemaphoreCreateMutex();
    bootgate_heap("boot");
    if (!ble_deferred() && !zb_deferred())
    {
        s_open = true;
        return;
    }
    ESP_LOGW(TAG, "%s%s wait for the boot TLS work (max %d s)", ble_deferred() ? "BLE " : "", zb_deferred() ? "Zigbee " : "", BOOTGATE_HARD_S);
    // the task stack is freed when it ends; the zigbee start runs on it (config + task creation only)
    if (xTaskCreate(task, "bootgate", 6144, NULL, 3, NULL) != pdPASS)
    {
        ESP_LOGE(TAG, "no task: start now");
        start_services(BG_HARD);
    }
}
