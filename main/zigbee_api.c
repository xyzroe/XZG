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
#include "xzg_zigbee.h"
#include "zb_core.h"
#include "zb_lib.h"
#include "esp_log.h"
#include "board.h"
#include "config.h"

extern ThisConfigStruct hwConfig;

// Web side of the local coordinator: the settings are saved by /saveParams (API_PAGE_ZIGBEE, api.c) into the NVS
// config of zigbee_glue.c, GET /api/zigbee/settings reads them; every other endpoint is served by the component over the core API (https://github.com/xyzroe/xzg_zigbee_coordinator/blob/main/docs/ZIGBEE_INTERFACES.md §4, §6).

static const char *const RESTART_KEYS[] = {"zbPort", "zbAdapter", "zbUrl", "zbBaud", "zbChannel"}; // §6: restart required

static cJSON *cfg_get(void)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    serializeZigbeeConfigToJson(&zbCfg, j);
    cJSON_AddNumberToObject(j, "zbPort", zigbee_glue_line()); // virtual: the UART modes (hw config) + zbUrl
    // virtual, read by the component's API guard (zb_http.c: 409 "disabled" unless zbMode==1): on = any line
    cJSON_AddNumberToObject(j, "zbMode", zigbee_glue_line() != ZB_LINE_OFF ? 1 : 0);
    cJSON_AddNumberToObject(j, "zbAdp1", zigbee_adapter_for_role(hwConfig.uart1.uartRole)); // read-only: a UART line
    cJSON_AddNumberToObject(j, "zbAdp2", zigbee_adapter_for_role(hwConfig.uart2.uartRole)); // takes the UART role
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
    return 0; // number or switch
}

// current config overlaid with the keys of the patch (unknown keys ignored) and validated, nothing written:
// *n = the new config, *hw = hw config with the UART modes of the new line
static esp_err_t cfg_patch_check(const cJSON *patch, ZigbeeConfigStruct *n_out, ThisConfigStruct *hw_out, int *line_out, bool *changed_restart_key_out)
{
    if (!cJSON_IsObject(patch)) return ESP_ERR_INVALID_ARG;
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
        if (!strcmp(it->string, "zbTxPower") && cJSON_IsNumber(it)) { // a number from a client is dBm; stored numbers are old values (default)
            char tp[8];
            snprintf(tp, sizeof(tp), "%d", it->valueint);
            cJSON_AddStringToObject(merged, it->string, tp);
            continue;
        }
        cJSON_AddItemToObject(merged, it->string, cJSON_Duplicate(it, true));
    }
    ZigbeeConfigStruct n;
    memset(&n, 0, sizeof(n));
    deserializeZigbeeConfigFromJson(&n, merged); // out-of-range numbers fall back to defaults there
    const cJSON *pj = cJSON_GetObjectItem(merged, "zbPort");
    const int line = cJSON_IsNumber(pj) ? pj->valueint : cJSON_IsString(pj) ? atoi(pj->valuestring) : -1;
    cJSON_Delete(merged);
    if (line < ZB_LINE_OFF || line > ZB_LINE_TCP) return ESP_ERR_INVALID_ARG;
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
    if (line == ZB_LINE_TCP && (strncmp(n.zbUrl, "tcp://", 6) != 0 || !n.zbUrl[6])) return ESP_ERR_INVALID_ARG;
    if (line != ZB_LINE_TCP) n.zbUrl[0] = '\0'; // the URL alone switches the TCP line on
    // UART line = that UART in local mode (hw config); the same check as the UARTs page (pins, USB, raw role)
    ThisConfigStruct hw = hwConfig;
    UartConfig *uu[2] = {&hw.uart1, &hw.uart2};
    for (int i = 0; i < 2; i++)
        if (uu[i]->mode == PORT_MODE_LOCAL || line == i + 1)
            uu[i]->mode = line == i + 1 ? PORT_MODE_LOCAL : PORT_MODE_NET;
    if (board_uart_modes_check(&hw)) return ESP_ERR_NOT_ALLOWED;
    if ((line == ZB_LINE_UART1 || line == ZB_LINE_UART2) && n.zbChannel == 0) n.zbChannel = 11; // "auto" only forms a network once
    *n_out = n;
    *hw_out = hw;
    *line_out = line;
    *changed_restart_key_out = changed_restart_key;
    return ESP_OK;
}

// cfg_patch_check, then saved (hw UART modes, zbCfg) and applied
static esp_err_t cfg_patch_apply(const cJSON *patch, const zb_net_req_t *net, bool *restart)
{
    const ZigbeeConfigStruct old = zbCfg;
    const int old_line = zigbee_glue_line();
    ZigbeeConfigStruct n;
    ThisConfigStruct hw;
    int line;
    bool changed_restart_key;
    esp_err_t e = cfg_patch_check(patch, &n, &hw, &line, &changed_restart_key);
    if (e != ESP_OK) return e;
    if (memcmp(&hw.uart1, &hwConfig.uart1, sizeof(hw.uart1)) || memcmp(&hw.uart2, &hwConfig.uart2, sizeof(hw.uart2)))
    {
        hwConfig = hw;
        if (saveHwConfig(&hwConfig) != ESP_OK) return ESP_FAIL; // reported by /saveParams (settings_errs)
    }

    const bool other_radio = old.zbAdapter != n.zbAdapter || old_line != line || (line == ZB_LINE_TCP && strcmp(old.zbUrl, n.zbUrl));
    // Another channel or identity = another network, all devices have to be paired again: only with net->overwrite (the
    // user confirmed it). Else the running network stays (a page that was open since before it was adopted, scripts).
    zb_adapter_info_t in = {0};
    const zb_adapter_ops_t *a = old_line ? zb_core_adapter() : NULL;
    const bool up = a && a->get_info && a->get_info(&in) == ESP_OK && in.channel;
    if (up && !other_radio && !net->overwrite && n.zbChannel != in.channel)
    {
        ESP_LOGW("zb_api", "channel %u ignored, the network is on %u (a new network needs zbNewNet=1)", n.zbChannel, in.channel);
        n.zbChannel = in.channel;
    }

    zbCfg = n;
    if (saveZigbeeConfig(&n) != ESP_OK) return ESP_FAIL;
    // another radio holds another network: adopt it on the next start instead of re-forming it with the saved
    // params of the previous one (switching .86 <-> .82 must keep both networks)
    if (other_radio)
        zb_core_forget_network();
    // own parameters: for a radio without a network, or instead of the one it holds (overwrite); used at the next start
    zb_net_req_t r = *net;
    r.channel = n.zbChannel;
    const bool request = line && (r.overwrite || ((r.pan_id || r.ext_pan_id || memcmp(r.net_key, (uint8_t[16]){0}, 16)) && !up));
    if (request && !zb_core_request_network(&r)) return ESP_ERR_NO_MEM;
    // Restart only matters while the coordinator runs (or is about to); /saveParams schedules it after the answer
    *restart = (changed_restart_key || request) && (old_line || line);
    if (old_line && !*restart) { // live keys (§6)
        if (old.zbMaxDev != n.zbMaxDev)
            zb_core_set_max_devices(zigbee_max_devices(n.zbMaxDev));
        if (old.zbTxPowerSet != n.zbTxPowerSet || old.zbTxPower != n.zbTxPower)
            xzg_zigbee_set_tx_power(n.zbTxPowerSet, n.zbTxPower); // radio keeps a set value until reset ("resetNeeded")
    }
    ESP_LOGI("zb_api", "settings saved, restart=%d", *restart);
    return ESP_OK;
}

static const char *err_text(esp_err_t e)
{
    return e == ESP_OK ? NULL : e == ESP_ERR_NOT_ALLOWED ? "uartBusy" : e == ESP_ERR_NO_MEM ? "noMem" : e == ESP_FAIL ? "saveFailed" : "badRequest";
}

const char *zigbee_cfg_check(const cJSON *cfg)
{
    ZigbeeConfigStruct n;
    ThisConfigStruct hw;
    int line;
    bool rk;
    return err_text(cfg_patch_check(cfg, &n, &hw, &line, &rk));
}

const char *zigbee_cfg_save(const cJSON *cfg, const cJSON *form, bool *restart)
{
    zb_net_req_t net = {0};
    const char *bad = zb_net_req_parse(cJSON_GetStringValue(cJSON_GetObjectItem(form, "zbPanId")), cJSON_GetStringValue(cJSON_GetObjectItem(form, "zbExtPanId")),
                                       cJSON_GetStringValue(cJSON_GetObjectItem(form, "zbNetKey")), &net);
    if (bad) return bad;
    const char *nn = cJSON_GetStringValue(cJSON_GetObjectItem(form, "zbNewNet"));
    net.overwrite = nn && !strcmp(nn, "1");
    esp_err_t e = cfg_patch_apply(cfg, &net, restart);
    memset(&net, 0, sizeof(net));
    return err_text(e);
}

esp_err_t zigbee_api_register(httpd_handle_t server)
{
    static const zb_http_hooks_t hooks = {.register_uri = access_register, .cfg_get = cfg_get};
    zb_http_set_hooks(&hooks);
    return zb_http_register(server);
}
#endif // CONFIG_XZG_ZIGBEE
