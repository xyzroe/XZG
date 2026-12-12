// Tuya actions (basic set, homed actions/tuya.cpp), line D
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "handlers_priv.h"

static int dp_send(zb_device_t *d, uint8_t ep, uint8_t cmd, uint8_t dp, uint8_t type, const uint8_t *val, uint8_t n)
{
    uint8_t pl[16];
    uint8_t seq = zbh_tsn();
    pl[0] = 0; pl[1] = seq; pl[2] = dp; pl[3] = type; pl[4] = 0; pl[5] = n;
    memcpy(pl + 6, val, n);
    return zbh_send_cmd(d, ep, ZCL_TUYA, 0, cmd, pl, (uint16_t)(6 + n));
}

// key (full, e.g. "status_2" or "temperature") -> dp item with "name"==key and "action":true
static int a_tuya_dp(zb_device_t *d, uint8_t ep, const cJSON *v)
{
    const char *name = zb_handlers_cur_key();
    const cJSON *map = zbh_opt(d, "tuyaDataPoints");
    uint8_t cmd = zbh_opt_bool(d, "tuyaCustomCommand") ? 0x04 : 0x00;
    if (!cJSON_IsObject(map)) return -1;
    for (const cJSON *it = map->child; it; it = it->next)
    {
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(it, "name"), *t = cJSON_GetObjectItemCaseSensitive(it, "type");
        if (!cJSON_IsString(n) || strcmp(n->valuestring, name) || !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(it, "action")) || !cJSON_IsString(t))
            continue;
        int dp = atoi(it->string);
        if (dp <= 0 || dp > 255) return -1;
        bool inv = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(it, "invert"));
        if (!strcmp(t->valuestring, "bool"))
        {
            const cJSON *en = zbh_opt_sub(d, name, "enum");
            int b = -1;
            if (cJSON_IsString(v))
            {
                for (int i = 0; i < cJSON_GetArraySize(en); i++)
                    if (cJSON_IsString(cJSON_GetArrayItem(en, i)) && !strcmp(cJSON_GetArrayItem(en, i)->valuestring, v->valuestring)) b = i;
                if (b < 0 && !strcmp(v->valuestring, "on")) b = 1;
                if (b < 0 && !strcmp(v->valuestring, "off")) b = 0;
                if (b < 0 && !strcmp(v->valuestring, "toggle") && d->state)
                {
                    const cJSON *cur = cJSON_GetObjectItemCaseSensitive(d->state, name);
                    b = cJSON_IsString(cur) && !strcmp(cur->valuestring, "on") ? 0 : 1;
                    inv = false;
                }
            }
            else
            {
                double x;
                if (zbh_num(v, &x)) b = x != 0;
            }
            if (b < 0) return -1;
            if (inv) b = !b;
            uint8_t val = (uint8_t)b;
            return dp_send(d, ep, cmd, (uint8_t)dp, 1, &val, 1);
        }
        if (!strcmp(t->valuestring, "value"))
        {
            double x, mn, mx, div, off = 0, adiv;
            if (!zbh_num(v, &x)) return -1;
            if (zbh_num(zbh_opt_sub(d, name, "min"), &mn) && x < mn) x = mn;
            if (zbh_num(zbh_opt_sub(d, name, "max"), &mx) && x > mx) x = mx;
            if (!zbh_num(cJSON_GetObjectItemCaseSensitive(it, "divider"), &div)) div = 1;
            if (!zbh_num(cJSON_GetObjectItemCaseSensitive(it, "actionDivider"), &adiv)) adiv = 1;
            zbh_num(cJSON_GetObjectItemCaseSensitive(it, "offset"), &off);
            int32_t r = (int32_t)round((x - off) * div * adiv);
            uint8_t b[4] = { (uint8_t)((uint32_t)r >> 24), (uint8_t)((uint32_t)r >> 16), (uint8_t)((uint32_t)r >> 8), (uint8_t)r };
            return dp_send(d, ep, cmd, (uint8_t)dp, 2, b, 4);
        }
        if (!strcmp(t->valuestring, "enum"))
        {
            const cJSON *en = zbh_opt_sub(d, name, "enum");
            int idx = -1;
            if (cJSON_IsString(v))
            {
                for (int i = 0; i < cJSON_GetArraySize(en); i++)
                    if (cJSON_IsString(cJSON_GetArrayItem(en, i)) && !strcmp(cJSON_GetArrayItem(en, i)->valuestring, v->valuestring)) idx = i;
            }
            else if (cJSON_IsNumber(v) && v->valueint >= 0 && v->valueint < 256)
                idx = v->valueint;
            else if (cJSON_IsBool(v))
                idx = cJSON_IsTrue(v);
            if (idx < 0) return -1;
            uint8_t val = (uint8_t)idx;
            return dp_send(d, ep, cmd, (uint8_t)dp, 4, &val, 1);
        }
        return -1;
    }
    return -1;
}

static int a_tuya_write_enum(zb_device_t *d, uint8_t ep, const cJSON *v, uint16_t cluster, uint16_t attr, const char *const *l)
{
    int i = zbh_enum_index(v, l);
    if (i < 0) return -1;
    uint8_t b = (uint8_t)i;
    return zbh_send_write(d, ep, cluster, 0, attr, 0x30, &b, 1);
}
static int a_tuya_pon(zb_device_t *d, uint8_t ep, const cJSON *v)
{
    static const char *const l[] = { "off", "on", "previous", NULL };
    return a_tuya_write_enum(d, ep, v, ZCL_ON_OFF, 0x8002, l);
}
static int a_tuya_indicator(zb_device_t *d, uint8_t ep, const cJSON *v)
{
    static const char *const l[] = { "off", "default", "inverted", "on", NULL };
    return a_tuya_write_enum(d, ep, v, ZCL_ON_OFF, 0x8001, l);
}
static int a_tuya_switch_type(zb_device_t *d, uint8_t ep, const cJSON *v)
{
    static const char *const l[] = { "toggle", "static", "momentary", NULL };
    return a_tuya_write_enum(d, ep, v, 0xE001, 0xD030, l);
}

const zb_action_entry_t zb_actions_tuya[] = {
    { "tuyaDataPoints", a_tuya_dp, ZCL_TUYA, "*" }, // any key listed in option tuyaDataPoints (full key incl. "_N")
    { "tuyaPowerOnStatus", a_tuya_pon, ZCL_ON_OFF, "powerOnStatus" },
    { "tuyaIndicatorMode", a_tuya_indicator, ZCL_ON_OFF, "indicatorMode" },
    { "tuyaSwitchType", a_tuya_switch_type, 0xE001, "switchType" },
    { NULL, NULL, 0, NULL },
};
