// Tuya properties (basic set, homed properties/tuya.cpp semantics), line D
// Data points are described by option "tuyaDataPoints": {"<dp>":{"name":"..","type":"bool|value|enum|raw",
//   "divider":10,"short":true,"round":true,"invert":true}}; enum labels / min / max come from options[name].
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "handlers_priv.h"

#define TUYA_RAW 0
#define TUYA_BOOL 1
#define TUYA_VALUE 2
#define TUYA_STRING 3
#define TUYA_ENUM 4
#define TUYA_BITMAP 5

static const cJSON *dp_item(const zb_device_t *d, uint8_t dp)
{
    char k[4];
    snprintf(k, sizeof(k), "%u", dp);
    return zbh_opt_sub(d, "tuyaDataPoints", k);
}

static const char *str_of(const cJSON *o, const char *k)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(v) ? v->valuestring : "";
}

static void dp_update(zb_device_t *d, uint8_t dp, uint8_t type, const uint8_t *v, uint16_t n, cJSON *st)
{
    const cJSON *item = dp_item(d, dp);
    const char *name = str_of(item, "name"), *ty = str_of(item, "type");
    if (!name[0]) return;
    if (!strcmp(ty, "bool"))
    {
        if (n < 1) return;
        bool b = v[0] != 0;
        if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, "invert"))) b = !b;
        const cJSON *en = zbh_opt_sub(d, name, "enum");
        if (cJSON_GetArraySize(en) == 2 && cJSON_IsString(cJSON_GetArrayItem(en, b)))
            zbh_set_str(st, name, cJSON_GetArrayItem(en, b)->valuestring);
        else
            zbh_set_bool(st, name, b);
    }
    else if (!strcmp(ty, "value"))
    {
        if (n != 4) return;
        int32_t raw = (int32_t)zcl_be32(v);
        double x = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, "short")) ? (double)(int16_t)raw : (double)raw;
        double div;
        if (!zbh_num(cJSON_GetObjectItemCaseSensitive(item, "divider"), &div) || div == 0) div = 1;
        x /= div;
        if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, "round"))) x = round(x);
        double mn, mx;
        if (zbh_num(zbh_opt_sub(d, name, "min"), &mn) && x < mn) return;
        if (zbh_num(zbh_opt_sub(d, name, "max"), &mx) && x > mx) return;
        if (!strcmp(name, "position"))
        {
            if (zbh_opt_bool(d, "invertCover")) x = 100 - x;
            zbh_set_str(st, "cover", x ? "open" : "closed");
        }
        zbh_set_num(st, name, x);
    }
    else if (!strcmp(ty, "enum"))
    {
        if (n < 1) return;
        const cJSON *en = zbh_opt_sub(d, name, "enum");
        const cJSON *lbl = cJSON_GetArrayItem(en, v[0]);
        const cJSON *t = zbh_opt_sub(d, name, "type");
        if (cJSON_IsString(lbl)) zbh_set_str(st, name, lbl->valuestring);
        else if (cJSON_IsString(t) && !strcmp(t->valuestring, "toggle")) zbh_set_bool(st, name, v[0] != 0);
        else zbh_set_num(st, name, v[0]);
    }
    else if (!strcmp(ty, "raw") && !strncmp(name, "electricity", 11) && n >= 8)
    {
        // electricity[_N]: voltage(2 BE)/10, current(3 BE: 1 pad + 2)/1000, power(3 BE)
        int id = name[11] == '_' ? name[12] - '0' : 0;
        char kv[16], kc[16], kp[16];
        snprintf(kv, sizeof(kv), id ? "voltage_%d" : "voltage", id);
        snprintf(kc, sizeof(kc), id ? "current_%d" : "current", id);
        snprintf(kp, sizeof(kp), id ? "power_%d" : "power", id);
        zbh_set_num(st, kv, ((v[0] << 8) | v[1]) / 10.0);
        zbh_set_num(st, kc, ((v[3] << 8) | v[4]) / 1000.0);
        zbh_set_num(st, kp, (v[6] << 8) | v[7]);
    }
    (void)type;
}

static void p_tuya_dp(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len, cJSON *st)
{
    (void)ep; (void)cluster;
    zcl_frame_t f;
    if (!zcl_parse(zcl, len, &f) || !zcl_is_cluster_cmd(&f)) return;
    if (f.cmd != 0x01 && f.cmd != 0x02 && f.cmd != 0x05 && f.cmd != 0x06) return;
    const uint8_t *p = f.payload;
    uint16_t left = f.plen;
    if (left < 2) return;
    p += 2; left -= 2; // sequence number
    while (left >= 4)
    {
        uint8_t dp = p[0], type = p[1];
        uint16_t n = (uint16_t)((p[2] << 8) | p[3]);
        if (n > left - 4) return;
        if ((type == TUYA_BOOL || type == TUYA_ENUM) && n != 1) return;
        if (type == TUYA_VALUE && n != 4) return;
        dp_update(d, dp, type, p + 4, n, st);
        p += 4 + n; left -= 4 + n;
    }
}

// Tuya on/off cluster attrs: 0x8001 indicator mode, 0x8002 power on status, 0x8004 switch type (TS0001..)
static void cb_tuya_onoff(zb_device_t *d, uint16_t attr, double v, const zcl_attr_t *a, cJSON *st)
{
    (void)d; (void)a;
    if (isnan(v)) return;
    int i = (int)v;
    if (attr == 0x8002)
    {
        static const char *const l[] = { "off", "on", "previous" };
        if (i >= 0 && i < 3) zbh_set_str(st, "powerOnStatus", l[i]);
    }
    else if (attr == 0x8001)
    {
        static const char *const l[] = { "off", "default", "inverted", "on" };
        if (i >= 0 && i < 4) zbh_set_str(st, "indicatorMode", l[i]);
    }
}
static void p_tuya_pon(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len, cJSON *st)
{
    (void)ep; (void)cluster;
    zbh_attrs(d, zcl, len, 0x8002, cb_tuya_onoff, st);
}
static void p_tuya_indicator(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len, cJSON *st)
{
    (void)ep; (void)cluster;
    zbh_attrs(d, zcl, len, 0x8001, cb_tuya_onoff, st);
}
static void cb_tuya_swtype(zb_device_t *d, uint16_t attr, double v, const zcl_attr_t *a, cJSON *st)
{
    (void)d; (void)a; (void)attr;
    static const char *const l[] = { "toggle", "static", "momentary" };
    if (!isnan(v) && v >= 0 && v < 3) zbh_set_str(st, "switchType", l[(int)v]);
}
static void p_tuya_switch_type(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len, cJSON *st)
{
    (void)ep; (void)cluster;
    zbh_attrs(d, zcl, len, 0xD030, cb_tuya_swtype, st);
}
// TS004x scene buttons: on/off cluster cmd 0xFD (click type)
static void p_tuya_button(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len, cJSON *st)
{
    (void)d; (void)ep; (void)cluster;
    zcl_frame_t f;
    if (!zcl_parse(zcl, len, &f) || !zcl_is_cluster_cmd(&f) || f.plen < 1) return;
    if (f.cmd == 0xFD)
    {
        static const char *const l[] = { "singleClick", "doubleClick", "hold" };
        if (f.payload[0] < 3) zbh_set_str(st, "action", l[f.payload[0]]);
    }
    else if (f.cmd == 0xFC)
        zbh_set_str(st, "action", f.payload[0] ? "rotateLeft" : "rotateRight");
}

const zb_prop_entry_t zb_props_tuya[] = {
    { "tuyaDataPoints", p_tuya_dp, ZCL_TUYA },
    { "tuyaPowerOnStatus", p_tuya_pon, ZCL_ON_OFF },
    { "tuyaIndicatorMode", p_tuya_indicator, ZCL_ON_OFF },
    { "tuyaSwitchType", p_tuya_switch_type, 0xE001 },
    { "tuyaButtonAction", p_tuya_button, ZCL_ON_OFF },
    { NULL, NULL, 0 },
};
