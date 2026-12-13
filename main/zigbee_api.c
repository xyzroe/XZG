#include "sdkconfig.h"
#if CONFIG_XZG_ZIGBEE
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include "zigbee_api.h"
#include "api.h"
#include "zigbee_glue.h"
#include "access.h"
#include "zb_http.h"
#include "zb_adapter.h"
#include "zb_core.h"
#include "zb_lib.h"
#include "esp_log.h"

// Web side of the local coordinator: the settings are saved by /saveParams (API_PAGE_ZIGBEE, api.c) into the NVS
// config of zigbee_glue.c, GET /api/zigbee/settings reads them; every other endpoint is served by the component over the core API (https://github.com/xyzroe/xzg_zigbee_coordinator/blob/main/docs/ZIGBEE_INTERFACES.md §4, §6).

static const char *const RESTART_KEYS[] = {"zbMode", "zbAdapter", "zbUart", "zbUrl", "zbBaud", "zbChannel"}; // §6: restart required

static cJSON *cfg_get(void)
{
    cJSON *j = cJSON_CreateObject();
    if (j) serializeZigbeeConfigToJson(&zbCfg, j);
    return j;
}

static bool needs_restart(const char *key)
{
    for (size_t i = 0; i < sizeof(RESTART_KEYS) / sizeof(RESTART_KEYS[0]); i++)
        if (!strcmp(key, RESTART_KEYS[i])) return true;
    return false;
}

static size_t field_capacity(const char *key)
{
    if (!strcmp(key, "zbUrl")) return sizeof(zbCfg.zbUrl);
    if (!strcmp(key, "zbLibUrl")) return sizeof(zbCfg.zbLibUrl);
    return 0; // number or switch
}

// current config overlaid with the keys of the patch (unknown keys ignored), then validated and saved
static esp_err_t cfg_patch(const cJSON *patch, bool *restart)
{
    if (!cJSON_IsObject(patch)) return ESP_ERR_INVALID_ARG;
    const ZigbeeConfigStruct old = zbCfg;
    cJSON *merged = cfg_get();
    if (!merged) return ESP_ERR_NO_MEM;
    bool changed_restart_key = false;
    const cJSON *it;
    cJSON_ArrayForEach(it, patch)
    {
        if (!it->string) continue;
        cJSON *cur = cJSON_DetachItemFromObject(merged, it->string);
        if (!cur) continue; // not a setting
        size_t cap = field_capacity(it->string);
        if (cap && cJSON_IsString(it) && strlen(it->valuestring) >= cap)
        {
            cJSON_Delete(cur);
            cJSON_Delete(merged);
            return ESP_ERR_INVALID_ARG; // would be cut off by the fixed-size field
        }
        if (!cJSON_Compare(cur, it, true) && needs_restart(it->string)) changed_restart_key = true;
        cJSON_Delete(cur);
        cJSON_AddItemToObject(merged, it->string, cJSON_Duplicate(it, true));
    }
    ZigbeeConfigStruct n;
    memset(&n, 0, sizeof(n));
    deserializeZigbeeConfigFromJson(&n, merged); // out-of-range numbers fall back to defaults there
    cJSON_Delete(merged);
    // a number the form sent must survive as is: reject instead of silently using a default (zbAdapter=9 -> ZStack)
    cJSON *eff = cJSON_CreateObject();
    if (!eff) return ESP_ERR_NO_MEM;
    serializeZigbeeConfigToJson(&n, eff);
    bool bad = false;
    cJSON_ArrayForEach(it, patch)
    {
        const cJSON *e = it->string ? cJSON_GetObjectItem(eff, it->string) : NULL;
        if (!cJSON_IsNumber(e)) continue;
        if (cJSON_IsNumber(it) ? it->valueint != e->valueint : cJSON_IsString(it) && atoi(it->valuestring) != e->valueint) bad = true;
    }
    cJSON_Delete(eff);
    if (bad) return ESP_ERR_INVALID_ARG;
    if (n.zbChannel && (n.zbChannel < 11 || n.zbChannel > 26)) return ESP_ERR_INVALID_ARG;
    if (n.zbMode == 1 && n.zbUart == 0 && (strncmp(n.zbUrl, "tcp://", 6) != 0 || !n.zbUrl[6])) return ESP_ERR_INVALID_ARG;
    // one port mode per UART (p.uart "Port"): the USB bridge and the local coordinator exclude each other
    if (n.zbMode == 1 && n.zbUart != 0 && zigbee_uart_conflict(n.zbUart)) return ESP_ERR_NOT_ALLOWED;
    if (n.zbMode == 1 && n.zbUart != 0 && n.zbChannel == 0) n.zbChannel = 11; // "auto" only forms a network once

    zbCfg = n;
    saveZigbeeConfig(&n);
    // another radio holds another network: adopt it on the next start instead of re-forming it with the saved
    // params of the previous one (switching .86 <-> .82 must keep both networks)
    if (old.zbAdapter != n.zbAdapter || old.zbUart != n.zbUart || (n.zbUart == 0 && strcmp(old.zbUrl, n.zbUrl)))
        zb_core_forget_network();
    // Restart only matters while the coordinator runs (or is about to); /saveParams schedules it after the answer
    *restart = changed_restart_key && (old.zbMode == 1 || n.zbMode == 1);
    if (old.zbMode == 1 && !*restart) { // live keys (§6)
        if (strcmp(old.zbLibUrl, n.zbLibUrl))
            zb_lib_set_url(n.zbLibUrl);
        if (old.zbMaxDev != n.zbMaxDev)
            zb_core_set_max_devices(MIN(n.zbMaxDev, CONFIG_XZG_ZIGBEE_MAX_DEVICES));
    }
    ESP_LOGI("zb_api", "settings saved, restart=%d", *restart);
    return ESP_OK;
}

const char *zigbee_cfg_save(const cJSON *cfg, bool *restart)
{
    esp_err_t e = cfg_patch(cfg, restart);
    return e == ESP_OK ? NULL : e == ESP_ERR_NOT_ALLOWED ? "uartBusy" : e == ESP_ERR_NO_MEM ? "noMem" : "badRequest";
}

esp_err_t zigbee_api_register(httpd_handle_t server)
{
    static const zb_http_hooks_t hooks = {.register_uri = access_register, .cfg_get = cfg_get};
    zb_http_set_hooks(&hooks);
    return zb_http_register(server);
}
#endif // CONFIG_XZG_ZIGBEE
