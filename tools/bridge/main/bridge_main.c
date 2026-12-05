// Migration bridge skeleton: init NVS, dry-run the legacy settings import (secrets masked), idle. No network yet.
#include <stdio.h>
#include <stdlib.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "legacy_import.h"

static const char *TAG = "bridge";

static void dump(const char *name, const cJSON *blob)
{
    if (!blob) {
        printf("bridge: %s: (absent -> IDF defaults)\n", name);
        return;
    }
    char *s = legacy_import_print_masked(blob);
    printf("bridge: %s: %s\n", name, s ? s : "(oom)");
    free(s);
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) {
        // never erase here: the NVS partition is the stash of the legacy settings
        ESP_LOGE(TAG, "nvs_flash_init: %s", esp_err_to_name(err));
    } else {
        struct legacy_import_result r;
        if (legacy_import_to_json(legacy_nvs_ops(), &r) == 0) {
            printf("bridge: DRY-RUN import, legacy keys found %d of %d looked up\n", r.keys_found, r.keys_total);
            dump("network-config", r.network);
            dump("system-config", r.system);
            dump("mqtt-config", r.mqtt);
            dump("vpn-config", r.vpn);
            dump("hw-config", r.hw);
            legacy_import_free(&r);
        }
    }
    for (;;) vTaskDelay(pdMS_TO_TICKS(10000));
}
