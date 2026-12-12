// Common ZCL actions (homed actions/common.cpp), line D
#include <math.h>
#include <string.h>
#include "handlers_priv.h"

#define ACT(fn) static int fn(zb_device_t *d, uint8_t ep, const cJSON *v)

static uint16_t trans_time(const zb_device_t *d) { return (uint16_t)zbh_opt_num(d, "transitionTime", 0); } // 1/10 s

ACT(a_status)
{
    static const char *const l[] = { "off", "on", "toggle", NULL };
    double n;
    if (cJSON_IsNumber(v)) // on with timed off, seconds
    {
        uint16_t t = (uint16_t)(v->valuedouble * 10);
        uint8_t pl[5] = { 0, (uint8_t)t, (uint8_t)(t >> 8), 0, 0 };
        return zbh_send_cmd(d, ep, ZCL_ON_OFF, 0, 0x42, pl, sizeof(pl));
    }
    int i = cJSON_IsBool(v) ? cJSON_IsTrue(v) : zbh_enum_index(v, l);
    if (i < 0) return -1;
    if (i == 2 && zbh_opt_bool(d, "softwareToggle") && d->state)
    {
        const cJSON *cur = cJSON_GetObjectItemCaseSensitive(d->state, "status");
        i = cJSON_IsString(cur) && !strcmp(cur->valuestring, "on") ? 0 : 1;
    }
    (void)n;
    return zbh_send_cmd(d, ep, ZCL_ON_OFF, 0, (uint8_t)i, NULL, 0);
}

ACT(a_level)
{
    double x;
    if (!zbh_num(v, &x) || x < 0) return -1;
    if (x > 254) x = 254;
    uint16_t t = trans_time(d);
    uint8_t pl[3] = { (uint8_t)x, (uint8_t)t, (uint8_t)(t >> 8) };
    return zbh_send_cmd(d, ep, ZCL_LEVEL, 0, 0x04, pl, sizeof(pl)); // move to level with on/off
}

static bool rgb_of(const cJSON *v, uint8_t rgb[3])
{
    if (cJSON_GetArraySize(v) != 3) return false;
    for (int i = 0; i < 3; i++)
    {
        const cJSON *c = cJSON_GetArrayItem(v, i);
        if (!cJSON_IsNumber(c) || c->valuedouble < 0 || c->valuedouble > 255) return false;
        rgb[i] = (uint8_t)c->valuedouble;
    }
    return true;
}

ACT(a_color_xy)
{
    uint8_t rgb[3];
    double x, y;
    if (!rgb_of(v, rgb)) return -1;
    zbh_rgb_to_xy(rgb, &x, &y);
    uint16_t cx = (uint16_t)round(x * 65535), cy = (uint16_t)round(y * 65535), t = trans_time(d);
    uint8_t pl[6] = { (uint8_t)cx, (uint8_t)(cx >> 8), (uint8_t)cy, (uint8_t)(cy >> 8), (uint8_t)t, (uint8_t)(t >> 8) };
    return zbh_send_cmd(d, ep, ZCL_COLOR, 0, 0x07, pl, sizeof(pl));
}

ACT(a_color_hs)
{
    uint8_t rgb[3];
    double h, s;
    if (!rgb_of(v, rgb)) return -1;
    zbh_rgb_to_hs(rgb, &h, &s);
    uint16_t t = trans_time(d);
    uint8_t pl[4] = { (uint8_t)round(h * 254 / 360), (uint8_t)round(s * 254), (uint8_t)t, (uint8_t)(t >> 8) };
    return zbh_send_cmd(d, ep, ZCL_COLOR, 0, 0x06, pl, sizeof(pl));
}

ACT(a_color_temperature)
{
    double x;
    if (!zbh_num(v, &x) || x < 0 || x > 65279) return -1;
    uint16_t m = (uint16_t)x, t = trans_time(d);
    uint8_t pl[4] = { (uint8_t)m, (uint8_t)(m >> 8), (uint8_t)t, (uint8_t)(t >> 8) };
    return zbh_send_cmd(d, ep, ZCL_COLOR, 0, 0x0A, pl, sizeof(pl));
}

ACT(a_cover_status)
{
    static const char *const n[] = { "open", "close", "stop", NULL }, *const inv[] = { "close", "open", "stop", NULL };
    bool flip = zbh_opt_bool(d, "invertCover") != zbh_opt_bool(d, "invertControls");
    int i = zbh_enum_index(v, flip ? inv : n);
    if (i < 0) return -1;
    return zbh_send_cmd(d, ep, ZCL_WINDOW_COVERING, 0, (uint8_t)i, NULL, 0);
}

ACT(a_cover_position)
{
    double x;
    if (!zbh_num(v, &x) || x < 0 || x > 100) return -1;
    uint8_t p = (uint8_t)x;
    if (!zbh_opt_bool(d, "invertCover")) p = (uint8_t)(100 - p); // ZCL lift percentage: 0 = open
    return zbh_send_cmd(d, ep, ZCL_WINDOW_COVERING, 0, 0x05, &p, 1);
}

ACT(a_thermostat)
{
    const char *k = zb_handlers_cur_key();
    double x;
    if (!strcmp(k, "systemMode"))
    {
        static const char *const l[] = { "off", "auto", "", "cool", "heat", "", "", "fan", "dry", NULL };
        int i = zbh_enum_index(v, l);
        if (i < 0 || !l[i][0]) return -1;
        uint8_t m = (uint8_t)i;
        return zbh_send_write(d, ep, ZCL_THERMOSTAT, 0, 0x001C, 0x30, &m, 1);
    }
    if (!zbh_num(v, &x)) return -1;
    if (!strcmp(k, "targetTemperature"))
    {
        int16_t t = (int16_t)round(x * 100);
        uint8_t b[2] = { (uint8_t)t, (uint8_t)((uint16_t)t >> 8) };
        return zbh_send_write(d, ep, ZCL_THERMOSTAT, 0, 0x0012, 0x29, b, 2);
    }
    if (!strcmp(k, "temperatureOffset") || !strcmp(k, "hysteresis"))
    {
        bool off = k[0] == 't';
        int8_t t = (int8_t)round(x * zbh_opt_num(d, off ? "temperatureOffsetDivider" : "hysteresisDivider", 10));
        return zbh_send_write(d, ep, ZCL_THERMOSTAT, 0, off ? 0x0010 : 0x0019, off ? 0x28 : 0x20, &t, 1);
    }
    return -1;
}

ACT(a_occupancy_timeout)
{
    double x;
    if (!zbh_num(v, &x) || x < 0 || x > 65535) return -1;
    uint16_t t = (uint16_t)x;
    uint8_t b[2] = { (uint8_t)t, (uint8_t)(t >> 8) };
    return zbh_send_write(d, ep, ZCL_OCCUPANCY, 0, 0x0010, 0x21, b, 2);
}

ACT(a_child_lock)
{
    double x;
    if (!zbh_num(v, &x)) return -1;
    uint8_t b = x ? 1 : 0;
    return zbh_send_write(d, ep, 0x0204, 0, 0x0001, 0x30, &b, 1);
}

ACT(a_power_on_status)
{
    static const char *const l[] = { "off", "on", "toggle", "previous", NULL };
    int i = zbh_enum_index(v, l);
    if (i < 0) return -1;
    uint8_t b = i == 3 ? 0xFF : (uint8_t)i;
    return zbh_send_write(d, ep, ZCL_ON_OFF, 0, 0x4003, 0x30, &b, 1);
}

ACT(a_switch_type)
{
    static const char *const l[] = { "toggle", "momentary", "multifunction", NULL };
    int i = zbh_enum_index(v, l);
    if (i < 0) return -1;
    uint8_t b = (uint8_t)i;
    return zbh_send_write(d, ep, 0x0007, 0, 0x0000, 0x30, &b, 1);
}

const zb_action_entry_t zb_actions_common[] = {
    { "status", a_status, ZCL_ON_OFF, "status" },
    { "level", a_level, ZCL_LEVEL, "level" },
    { "coverStatus", a_cover_status, ZCL_WINDOW_COVERING, "cover" },
    { "coverPosition", a_cover_position, ZCL_WINDOW_COVERING, "position" },
    { "thermostat", a_thermostat, ZCL_THERMOSTAT, "targetTemperature|systemMode|temperatureOffset|hysteresis" },
    { "colorHS", a_color_hs, ZCL_COLOR, "color" },
    { "colorXY", a_color_xy, ZCL_COLOR, "color" },
    { "colorTemperature", a_color_temperature, ZCL_COLOR, "colorTemperature" },
    { "occupancyTimeout", a_occupancy_timeout, ZCL_OCCUPANCY, "occupancyTimeout" },
    { "childLock", a_child_lock, 0x0204, "childLock" },
    { "powerOnStatus", a_power_on_status, ZCL_ON_OFF, "powerOnStatus" },
    { "switchType", a_switch_type, 0x0007, "switchType" },
    { NULL, NULL, 0, NULL },
};
