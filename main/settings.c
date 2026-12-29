#include <stddef.h>
#include "sdkconfig.h"
#include "config.h"
#include "board.h"
#include "access.h"
#include "ble_glue.h"
#include "zigbee_glue.h"
#include "ir_glue.h"
#include "settings.h"

extern ThisConfigStruct hwConfig;
extern NetworkConfigStruct networkCfg;
extern SystemConfigStruct systemCfg;
extern MqttConfigStruct mqttCfg;
extern VpnConfigStruct vpnCfg;
extern LogConfigStruct logCfg;

static void hw_from(ThisConfigStruct *c, const cJSON *o) { board_cfg_defaults(c); board_cfg_from_json(c, o); }
static void access_from(AccessConfigStruct *c, const cJSON *o) { access_from_json(c, o); access_apply(); }
static void mqtt_from(MqttConfigStruct *c, const cJSON *o) { deserializeMqttConfigFromJson(c, o, NULL); }
static void mqtt_to(const MqttConfigStruct *c, cJSON *o) { serializeMqttConfigToJson(c, o, NULL); }
static void vpn_to(const VpnConfigStruct *c, cJSON *o) { serializeVpnConfigToJson(c, o, NULL); }

// X(name, NVS key, type, variable, from JSON (absent keys = defaults), to JSON, check before a restore or NULL)
#if CONFIG_XZG_ZIGBEE
#define GROUP_ZIGBEE(X) X(Zigbee, "zbCfg", ZigbeeConfigStruct, zbCfg, deserializeZigbeeConfigFromJson, serializeZigbeeConfigToJson, NULL)
#else
#define GROUP_ZIGBEE(X)
#endif
#if CONFIG_XZG_IR
#define GROUP_IR(X) X(Ir, "irCfg", IrConfigStruct, irCfg, ir_cfg_from_json, ir_cfg_to_json, NULL)
#else
#define GROUP_IR(X)
#endif
AutomationConfigStruct automationCfg;
static void au_from(AutomationConfigStruct *c, const cJSON *o)
{
    const cJSON *v;
    c->on = cJSON_IsTrue(cJSON_GetObjectItem(o, "on"));
    c->safe = cJSON_IsTrue(cJSON_GetObjectItem(o, "safe"));
    v = cJSON_GetObjectItem(o, "lat");
    c->lat = cJSON_IsNumber(v) && v->valuedouble >= -90 && v->valuedouble <= 90 ? (float)v->valuedouble : 0;
    v = cJSON_GetObjectItem(o, "lon");
    c->lon = cJSON_IsNumber(v) && v->valuedouble >= -180 && v->valuedouble <= 180 ? (float)v->valuedouble : 0;
#define AU_NUM(f, key, lo, hi, def) v = cJSON_GetObjectItem(o, key); c->f = cJSON_IsNumber(v) && v->valuedouble >= lo && v->valuedouble <= hi ? v->valueint : def;
    AU_NUM(rate_n, "rateN", 1, 100, 10)
    AU_NUM(rate_win, "rateWin", 1, 255, 10)
    AU_NUM(rate_off, "rateOff", 1, 3600, 60)
    AU_NUM(cap, "cap", 1, 100, 20)
    AU_NUM(delay, "delay", 10, 600, 60)
#undef AU_NUM
}
static void au_to(const AutomationConfigStruct *c, cJSON *o)
{
    cJSON_AddBoolToObject(o, "on", c->on);
    cJSON_AddBoolToObject(o, "safe", c->safe);
    cJSON_AddNumberToObject(o, "lat", c->lat);
    cJSON_AddNumberToObject(o, "lon", c->lon);
    cJSON_AddNumberToObject(o, "rateN", c->rate_n);
    cJSON_AddNumberToObject(o, "rateWin", c->rate_win);
    cJSON_AddNumberToObject(o, "rateOff", c->rate_off);
    cJSON_AddNumberToObject(o, "cap", c->cap);
    cJSON_AddNumberToObject(o, "delay", c->delay);
}
#define GROUP_AUTOMATION(X) X(Automation, "automationCfg", AutomationConfigStruct, automationCfg, au_from, au_to, NULL) // also without CONFIG_XZG_AUTOMATION: automation_glue.c links
#define GROUPS(X) \
    X(Hw, "hw-config", ThisConfigStruct, hwConfig, hw_from, board_cfg_to_json, NULL) \
    X(Network, "network-config", NetworkConfigStruct, networkCfg, deserializeNetworkConfigFromJson, serializeNetworkConfigToJson, NULL) \
    X(System, "system-config", SystemConfigStruct, systemCfg, deserializeSystemConfigFromJson, serializeSystemConfigToJson, NULL) \
    X(Mqtt, "mqtt-config", MqttConfigStruct, mqttCfg, mqtt_from, mqtt_to, NULL) \
    X(Vpn, "vpn-config", VpnConfigStruct, vpnCfg, deserializeVpnConfigFromJson, vpn_to, NULL) \
    X(Log, "logCfg", LogConfigStruct, logCfg, deserializeLogConfigFromJson, serializeLogConfigToJson, NULL) \
    X(Access, "accessCfg", AccessConfigStruct, accessCfg, access_from, access_to_json, access_restore_check) \
    X(Ble, "bleCfg", BleConfigStruct, bleCfg, ble_cfg_from_json, ble_cfg_to_json, NULL) \
    GROUP_ZIGBEE(X) \
    GROUP_IR(X) \
    GROUP_AUTOMATION(X)

#define DEFINE(name, key, type, var, from, to, check) \
    _Static_assert(sizeof(key) <= 16, "NVS key: 15 characters at most"); \
    void load##name##Config(type *c) \
    { \
        cJSON *o = loadJsonFromNvs(key); \
        if (!o) o = cJSON_CreateObject(); \
        from(c, o); \
        cJSON_Delete(o); \
    } \
    void save##name##Config(const type *c) \
    { \
        cJSON *o = cJSON_CreateObject(); \
        to(c, o); \
        saveJsonToNvs(key, o); \
        cJSON_Delete(o); \
    } \
    static void boot_##name(void) { load##name##Config(&var); }
GROUPS(DEFINE)

static const struct
{
    const char *key;
    void (*load)(void);
    const char *(*check)(cJSON *blob, const ipu_addr_t *reqIp);
} s_groups[] = {
#define ROW(name, key, type, var, from, to, check) {key, boot_##name, check},
    GROUPS(ROW)
};
#define N_GROUPS ((int)(sizeof(s_groups) / sizeof(s_groups[0])))

void settings_load_all(void)
{
    for (int i = 0; i < N_GROUPS; i++)
        s_groups[i].load();
}

const char *settings_key(int i) { return i >= 0 && i < N_GROUPS ? s_groups[i].key : NULL; }

const char *settings_restore_check(int i, cJSON *blob, const ipu_addr_t *reqIp)
{
    return s_groups[i].check ? s_groups[i].check(blob, reqIp) : NULL;
}
