#include "sdkconfig.h"
#if CONFIG_XZG_ZIGBEE
#include <string.h>
#include "zigbee_glue.h"
#include "esp_log.h"
#include <stdlib.h>
#include "config.h"
#include "xzg_zigbee.h"

#define TAG "zb_glue"

ZigbeeConfigStruct zbCfg;

void serializeZigbeeConfigToJson(const ZigbeeConfigStruct *c, cJSON *o)
{
    cJSON_AddNumberToObject(o, "zbMode", c->zbMode);
    cJSON_AddNumberToObject(o, "zbAdapter", c->zbAdapter);
    cJSON_AddNumberToObject(o, "zbUart", c->zbUart);
    cJSON_AddStringToObject(o, "zbUrl", c->zbUrl);
    cJSON_AddNumberToObject(o, "zbBaud", c->zbBaud);
    cJSON_AddNumberToObject(o, "zbChannel", c->zbChannel);
    cJSON_AddStringToObject(o, "zbLibUrl", c->zbLibUrl);
    cJSON_AddNumberToObject(o, "zbMaxDev", c->zbMaxDev);
    cJSON_AddBoolToObject(o, "zbHaDisc", c->zbHaDisc);
    cJSON_AddBoolToObject(o, "zbHomedDisc", c->zbHomedDisc);
    cJSON_AddNumberToObject(o, "zbTxPower", c->zbTxPower);
}

static int num(const cJSON *o, const char *k, int def, int lo, int hi)
{
    const cJSON *v = cJSON_GetObjectItem(o, k);
    int n = cJSON_IsNumber(v) ? v->valueint : (cJSON_IsString(v) ? atoi(v->valuestring) : def);
    return n < lo || n > hi ? def : n;
}

static void str(const cJSON *o, const char *k, char *dst, size_t sz, const char *def)
{
    const cJSON *v = cJSON_GetObjectItem(o, k);
    strlcpy(dst, cJSON_IsString(v) ? v->valuestring : def, sz);
}

static bool flag(const cJSON *o, const char *k, bool def)
{
    const cJSON *v = cJSON_GetObjectItem(o, k);
    if (cJSON_IsBool(v)) return cJSON_IsTrue(v);
    if (cJSON_IsNumber(v)) return v->valueint != 0;
    if (cJSON_IsString(v)) return strcmp(v->valuestring, "on") == 0 || strcmp(v->valuestring, "1") == 0 || strcmp(v->valuestring, "true") == 0;
    return def;
}

void deserializeZigbeeConfigFromJson(ZigbeeConfigStruct *c, const cJSON *o)
{
    c->zbMode = num(o, "zbMode", 0, 0, 1);
    c->zbAdapter = num(o, "zbAdapter", 0, 0, 4);
    c->zbUart = num(o, "zbUart", 0, 0, 2);
    str(o, "zbUrl", c->zbUrl, sizeof(c->zbUrl), "");
    c->zbBaud = num(o, "zbBaud", 115200, 9600, 4000000);
    c->zbChannel = num(o, "zbChannel", 0, 0, 26);
    str(o, "zbLibUrl", c->zbLibUrl, sizeof(c->zbLibUrl), "");
    c->zbMaxDev = num(o, "zbMaxDev", 150, 1, 400);
    c->zbHaDisc = flag(o, "zbHaDisc", true);
    c->zbHomedDisc = flag(o, "zbHomedDisc", false);
    c->zbTxPower = num(o, "zbTxPower", 0, 0, 30);
}

void saveZigbeeConfig(const ZigbeeConfigStruct *c)
{
    cJSON *j = cJSON_CreateObject();
    serializeZigbeeConfigToJson(c, j);
    saveJsonToNvs("zbCfg", j);
    cJSON_Delete(j);
}

void loadZigbeeConfig(ZigbeeConfigStruct *c)
{
    cJSON *j = loadJsonFromNvs("zbCfg");
    cJSON *e = j ? j : cJSON_CreateObject();
    deserializeZigbeeConfigFromJson(c, e);
    cJSON_Delete(e);
}

void zigbee_glue_start(void)
{
    if (!zbCfg.zbMode)
        return;
    // TODO(line A): fill xzg_zigbee_config_t from zbCfg + UartConfig and call xzg_zigbee_start()
    ESP_LOGW(TAG, "local coordinator not implemented yet");
}

bool zigbee_glue_owns_uart(int n)
{
    return zbCfg.zbMode == 1 && zbCfg.zbUart == n;
}

cJSON *zigbee_status_json(void)
{
    return xzg_zigbee_status_json();
}
#endif // CONFIG_XZG_ZIGBEE
