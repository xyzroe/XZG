// Common ZCL properties (homed properties/common.cpp + ias.cpp names and scaling), line D
#include <math.h>
#include <string.h>
#include "handlers_priv.h"

#define PROP(fn) static void fn(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len, cJSON *st)
#define UNUSED_ARGS (void)ep; (void)cluster
#define NUMCB(fn) static void fn(zb_device_t *d, uint16_t attr, double v, const zcl_attr_t *a, cJSON *st)

static int percentage(double min, double max, double v)
{
    if (v <= min) return 0;
    if (v >= max) return 100;
    return (int)round((v - min) / (max - min) * 100);
}

// ---- power configuration ----
NUMCB(cb_batt_v) { (void)attr; (void)a; if (!isnan(v)) zbh_set_num(st, "battery", percentage(2850, 3000, v * 100)); (void)d; }
PROP(p_battery_voltage) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0x0020, cb_batt_v, st); }
NUMCB(cb_batt_p)
{
    (void)attr; (void)a;
    if (isnan(v) || v == 0xFF) return;
    zbh_set_num(st, "battery", cJSON_IsTrue(zbh_opt_sub(d, "battery", "undivided")) ? v : v / 2.0);
}
PROP(p_battery_percentage) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0x0021, cb_batt_p, st); }

// ---- simple numeric measurements: attr -> key / divider (signed handled by the ZCL type) ----
typedef struct { uint16_t attr; const char *key; double div; cJSON *st; } simple_ctx_t;
static void simple_cb(const zcl_attr_t *a, void *arg)
{
    simple_ctx_t *c = arg;
    double v;
    if (a->id != c->attr || !zcl_value_num(a->type, a->val, a->vlen, &v)) return;
    zbh_set_num(c->st, c->key, v / c->div);
}
static void simple(zb_device_t *d, const uint8_t *zcl, uint16_t len, uint16_t attr, const char *key, double div, cJSON *st)
{
    zcl_frame_t f;
    (void)d;
    if (!zcl_parse(zcl, len, &f)) return;
    simple_ctx_t c = { attr, key, div, st };
    zcl_foreach_attr(&f, simple_cb, &c);
}

PROP(p_device_temperature) { UNUSED_ARGS; simple(d, zcl, len, 0x0000, "temperature", 1, st); }
PROP(p_temperature) { UNUSED_ARGS; simple(d, zcl, len, 0x0000, "temperature", 100, st); }
PROP(p_flow) { UNUSED_ARGS; simple(d, zcl, len, 0x0000, "flow", 10, st); }
PROP(p_humidity) // homed Humidity: /humidityDivider, > 100 -> /10 more
{
    UNUSED_ARGS;
    simple(d, zcl, len, 0x0000, "humidity", zbh_opt_num(d, "humidityDivider", 100), st);
    const cJSON *h = cJSON_GetObjectItemCaseSensitive(st, "humidity");
    if (cJSON_IsNumber(h) && h->valuedouble > 100) zbh_set_num(st, "humidity", h->valuedouble / 10);
}
PROP(p_moisture) { UNUSED_ARGS; simple(d, zcl, len, 0x0000, "moisture", 100, st); }
PROP(p_pm25) { UNUSED_ARGS; simple(d, zcl, len, 0x0000, "pm25", 1, st); }
PROP(p_voc) { UNUSED_ARGS; simple(d, zcl, len, 0x0000, "voc", 1, st); }
PROP(p_level) { UNUSED_ARGS; simple(d, zcl, len, 0x0000, "level", 1, st); }
PROP(p_analog_input) { UNUSED_ARGS; simple(d, zcl, len, 0x0055, "analogInput", 1, st); }
PROP(p_color_temperature) { UNUSED_ARGS; simple(d, zcl, len, 0x0007, "colorTemperature", 1, st); }
PROP(p_occupancy_timeout) { UNUSED_ARGS; simple(d, zcl, len, 0x0010, "occupancyTimeout", 1, st); }
PROP(p_frequency) { UNUSED_ARGS; simple(d, zcl, len, 0x0300, "frequency", zbh_opt_num(d, "frequencyDivider", 1), st); }
PROP(p_power_factor) { UNUSED_ARGS; simple(d, zcl, len, 0x0510, "powerFactor", 100, st); }

PROP(p_pressure)
{
    UNUSED_ARGS;
    const cJSON *u = zbh_opt_sub(d, "pressure", "unit");
    simple(d, zcl, len, 0x0000, "pressure", cJSON_IsString(u) && !strcmp(u->valuestring, "mmHg") ? 1.33322 : 10.0, st);
}

NUMCB(cb_co2) { (void)attr; (void)a; (void)d; if (!isnan(v)) zbh_set_num(st, "co2", round(v < 1 ? v * 1000000 : v)); }
PROP(p_co2) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0x0000, cb_co2, st); }

NUMCB(cb_illum)
{
    (void)attr; (void)a;
    if (isnan(v)) return;
    if (zbh_opt_bool(d, "illuminanceRaw") || cJSON_IsTrue(zbh_opt_sub(d, "illuminance", "raw"))) zbh_set_num(st, "illuminance", v);
    else zbh_set_num(st, "illuminance", v ? round(pow(10, (v - 1) / 10000.0)) : 0);
}
PROP(p_illuminance) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0x0000, cb_illum, st); }

NUMCB(cb_status) { (void)attr; (void)a; (void)d; if (!isnan(v)) zbh_set_str(st, "status", v ? "on" : "off"); }
PROP(p_status) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0x0000, cb_status, st); }

NUMCB(cb_occ) { (void)attr; (void)a; (void)d; if (!isnan(v)) zbh_set_bool(st, "occupancy", ((int)v & 1) != 0); }
PROP(p_occupancy) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0x0000, cb_occ, st); }

NUMCB(cb_childlock) { (void)attr; (void)a; (void)d; if (!isnan(v)) zbh_set_bool(st, "childLock", v != 0); }
PROP(p_child_lock) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0x0001, cb_childlock, st); }

NUMCB(cb_pos)
{
    (void)attr; (void)a;
    if (isnan(v)) return;
    int p = (int)v;
    if (zbh_opt_bool(d, "invertCover")) p = 100 - p;
    zbh_set_str(st, "cover", p ? "open" : "closed");
    zbh_set_num(st, "position", p);
}
PROP(p_cover_position) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0x0008, cb_pos, st); }

NUMCB(cb_pon)
{
    (void)attr; (void)a; (void)d;
    if (isnan(v)) return;
    int i = (int)v;
    zbh_set_str(st, "powerOnStatus", i == 0 ? "off" : i == 1 ? "on" : i == 2 ? "toggle" : "previous");
}
PROP(p_power_on_status) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0x4003, cb_pon, st); }

NUMCB(cb_switch_type)
{
    (void)attr; (void)a; (void)d;
    static const char *const l[] = { "toggle", "momentary", "multifunction" };
    if (!isnan(v) && v >= 0 && v < 3) zbh_set_str(st, "switchType", l[(int)v]);
}
PROP(p_switch_type) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0x0000, cb_switch_type, st); }

// ---- metering / electrical ----
NUMCB(cb_energy)
{
    (void)a;
    if (isnan(v)) return;
    double div = zbh_opt_num(d, "energyDivider", 1);
    const char *k = attr == 0x0000 ? "energy" : attr == 0x0100 ? "energyT1" : attr == 0x0102 ? "energyT2" : attr == 0x0104 ? "energyT3" : attr == 0x0106 ? "energyT4" : NULL;
    if (k) zbh_set_num(st, k, v / div);
}
PROP(p_energy) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0xFFFF, cb_energy, st); }

NUMCB(cb_voltage)
{
    (void)a;
    if (isnan(v) || (attr != 0x0505 && attr != 0x0100)) return;
    zbh_set_num(st, "voltage", v / zbh_opt_num(d, attr != 0x0100 ? "acVoltageDivider" : "dcVoltageDivider", 1));
}
PROP(p_voltage) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0xFFFF, cb_voltage, st); }
NUMCB(cb_current)
{
    (void)a;
    if (isnan(v) || (attr != 0x0508 && attr != 0x0103)) return;
    zbh_set_num(st, "current", v / zbh_opt_num(d, attr != 0x0103 ? "acCurrentDivider" : "dcCurrentDivider", 1));
}
PROP(p_current) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0xFFFF, cb_current, st); }
NUMCB(cb_power)
{
    (void)a;
    if (isnan(v) || (attr != 0x050B && attr != 0x0106)) return;
    zbh_set_num(st, "power", v / zbh_opt_num(d, attr != 0x0106 ? "acPowerDivider" : "dcPowerDivider", 1));
}
PROP(p_power) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0xFFFF, cb_power, st); }

// ---- thermostat ----
NUMCB(cb_thermo)
{
    (void)a;
    if (isnan(v)) return;
    switch (attr)
    {
    case 0x0000: if (v != -32768) zbh_set_num(st, "temperature", v / 100.0); break;
    case 0x0012: zbh_set_num(st, "targetTemperature", v / 100.0); break;
    case 0x0010: zbh_set_num(st, "temperatureOffset", v / zbh_opt_num(d, "temperatureOffsetDivider", 10)); break;
    case 0x0019: zbh_set_num(st, "hysteresis", v / zbh_opt_num(d, "hysteresisDivider", 10)); break;
    case 0x001C:
    {
        int m = (int)v;
        const char *s = m == 0 ? "off" : m == 1 ? "auto" : m == 3 ? "cool" : m == 4 ? "heat" : m == 7 ? "fan" : m == 8 ? "dry" : NULL;
        if (s) zbh_set_str(st, "systemMode", s);
        break;
    }
    case 0x0029: zbh_set_bool(st, "running", v != 0); break;
    default: break;
    }
}
PROP(p_thermostat) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0xFFFF, cb_thermo, st); }

// ---- color: report attrs -> RGB list as in homed ----
typedef struct { double h, s, x, y; bool hh, hs, hx, hy; } color_acc_t;
static void color_cb(const zcl_attr_t *a, void *arg)
{
    color_acc_t *c = arg;
    double v;
    if (!zcl_value_num(a->type, a->val, a->vlen, &v)) return;
    switch (a->id)
    {
    case 0x0000: c->h = v; c->hh = true; break;
    case 0x0001: c->s = v; c->hs = true; break;
    case 0x0003: c->x = v; c->hx = true; break;
    case 0x0004: c->y = v; c->hy = true; break;
    default: break;
    }
}
static void put_rgb(cJSON *st, const uint8_t rgb[3])
{
    int v[3] = { rgb[0], rgb[1], rgb[2] };
    cJSON *arr = cJSON_CreateIntArray(v, 3);
    if (cJSON_GetObjectItemCaseSensitive(st, "color")) cJSON_ReplaceItemInObjectCaseSensitive(st, "color", arr);
    else cJSON_AddItemToObject(st, "color", arr);
}
// Partial report (only x or only y): the missing component comes from the last known d->state "color".
PROP(p_color_xy)
{
    UNUSED_ARGS;
    zcl_frame_t f;
    color_acc_t c = { 0 };
    if (!zcl_parse(zcl, len, &f)) return;
    zcl_foreach_attr(&f, color_cb, &c);
    if (!c.hx && !c.hy) return;
    double x = c.x / 65535.0, y = c.y / 65535.0;
    if (!c.hx || !c.hy)
    {
        const cJSON *old = d->state ? cJSON_GetObjectItemCaseSensitive(d->state, "color") : NULL;
        double ox = 0.3127, oy = 0.3290;
        if (cJSON_GetArraySize(old) == 3)
        {
            uint8_t o[3] = { (uint8_t)cJSON_GetArrayItem(old, 0)->valueint, (uint8_t)cJSON_GetArrayItem(old, 1)->valueint, (uint8_t)cJSON_GetArrayItem(old, 2)->valueint };
            zbh_rgb_to_xy(o, &ox, &oy);
        }
        if (!c.hx) x = ox;
        if (!c.hy) y = oy;
    }
    uint8_t rgb[3];
    zbh_xy_to_rgb(x, y, rgb);
    put_rgb(st, rgb);
}
PROP(p_color_hs)
{
    UNUSED_ARGS;
    zcl_frame_t f;
    color_acc_t c = { 0 };
    if (!zcl_parse(zcl, len, &f)) return;
    zcl_foreach_attr(&f, color_cb, &c);
    if (!c.hh && !c.hs) return;
    double h = c.h * 360.0 / 254.0, s = c.s / 254.0;
    if (!c.hh || !c.hs)
    {
        const cJSON *old = d->state ? cJSON_GetObjectItemCaseSensitive(d->state, "color") : NULL;
        double oh = 0, os = 0;
        if (cJSON_GetArraySize(old) == 3)
        {
            uint8_t o[3] = { (uint8_t)cJSON_GetArrayItem(old, 0)->valueint, (uint8_t)cJSON_GetArrayItem(old, 1)->valueint, (uint8_t)cJSON_GetArrayItem(old, 2)->valueint };
            zbh_rgb_to_hs(o, &oh, &os);
        }
        if (!c.hh) h = oh;
        if (!c.hs) s = os;
    }
    uint8_t rgb[3];
    zbh_hs_to_rgb(h, s, rgb);
    put_rgb(st, rgb);
}
NUMCB(cb_cmode) { (void)attr; (void)a; (void)d; if (!isnan(v)) zbh_set_bool(st, "colorMode", (int)v != 2); }
PROP(p_color_mode) { UNUSED_ARGS; zbh_attrs(d, zcl, len, 0x0008, cb_cmode, st); }

// ---- client -> server commands from remotes (actions) ----
static bool cluster_cmd(const uint8_t *zcl, uint16_t len, zcl_frame_t *f)
{
    return zcl_parse(zcl, len, f) && zcl_is_cluster_cmd(f) && !(f->fc & ZCL_FC_DIR_SRV);
}
PROP(p_status_action)
{
    UNUSED_ARGS; (void)d;
    zcl_frame_t f;
    if (!cluster_cmd(zcl, len, &f)) return;
    const char *s = f.cmd == 0 ? "off" : f.cmd == 1 ? "on" : f.cmd == 2 ? "toggle" : NULL;
    if (s) zbh_set_str(st, "action", s);
}
PROP(p_level_action)
{
    UNUSED_ARGS; (void)d;
    zcl_frame_t f;
    if (!cluster_cmd(zcl, len, &f)) return;
    const uint8_t *p = f.payload;
    switch (f.cmd)
    {
    case 0x00: case 0x04:
        if (f.plen < 3) return;
        zbh_set_str(st, "action", "moveToLevel");
        zbh_set_num(st, "level", p[0]);
        zbh_set_num(st, "moveTime", zcl_le16(p + 1));
        break;
    case 0x01: case 0x05:
        if (f.plen < 2) return;
        zbh_set_str(st, "action", p[0] ? "moveLevelDown" : "moveLevelUp");
        zbh_set_num(st, "moveRate", p[1]);
        break;
    case 0x02: case 0x06:
        if (f.plen < 2) return;
        zbh_set_str(st, "action", p[0] ? "stepLevelDown" : "stepLevelUp");
        zbh_set_num(st, "stepSize", p[1]);
        break;
    case 0x03: case 0x07: zbh_set_str(st, "action", "stopLevel"); break;
    default: break;
    }
}
PROP(p_cover_action)
{
    UNUSED_ARGS; (void)d;
    zcl_frame_t f;
    if (!cluster_cmd(zcl, len, &f)) return;
    const char *s = f.cmd == 0 ? "open" : f.cmd == 1 ? "close" : f.cmd == 2 ? "stop" : NULL;
    if (s) zbh_set_str(st, "action", s);
}
PROP(p_color_action)
{
    UNUSED_ARGS; (void)d;
    zcl_frame_t f;
    if (!cluster_cmd(zcl, len, &f)) return;
    const uint8_t *p = f.payload;
    switch (f.cmd)
    {
    case 0x0A:
        if (f.plen < 4) return;
        zbh_set_str(st, "action", "moveToColorTemperature");
        zbh_set_num(st, "colorTemperature", zcl_le16(p));
        zbh_set_num(st, "moveTime", zcl_le16(p + 2));
        break;
    case 0x47: zbh_set_str(st, "action", "stopColor"); break;
    case 0x4B:
        if (f.plen < 3) return;
        zbh_set_str(st, "action", p[0] == 0 ? "stopColorTemperature" : p[0] == 1 ? "moveColorTemperatureUp" : "moveColorTemperatureDown");
        if (p[0]) zbh_set_num(st, "moveRate", zcl_le16(p + 1));
        break;
    default: break;
    }
}
PROP(p_scene)
{
    UNUSED_ARGS; (void)d;
    zcl_frame_t f;
    if (!cluster_cmd(zcl, len, &f) || f.cmd != 0x05 || f.plen < 3) return; // recall scene: group(2) scene(1)
    zbh_set_num(st, "scene", f.payload[2]);
}

// ---- IAS zone: zone status change notification (cmd 0x00 server->client) or attr 0x0002 ----
static void ias_cb(const zcl_attr_t *a, void *arg)
{
    double v;
    if (a->id == 0x0002 && zcl_value_num(a->type, a->val, a->vlen, &v)) *(int *)arg = (int)v;
}
static int ias_status(const uint8_t *zcl, uint16_t len)
{
    zcl_frame_t f;
    if (!zcl_parse(zcl, len, &f)) return -1;
    if (zcl_is_cluster_cmd(&f)) return f.cmd == 0x00 && f.plen >= 2 ? zcl_le16(f.payload) : -1;
    int r = -1;
    zcl_foreach_attr(&f, ias_cb, &r);
    return r;
}
static void ias(const uint8_t *zcl, uint16_t len, const char *key, cJSON *st)
{
    int s = ias_status(zcl, len);
    if (s < 0) return;
    zbh_set_bool(st, key, (s & 0x0003) != 0);
    zbh_set_bool(st, "tamper", (s & 0x0004) != 0);
    zbh_set_bool(st, "batteryLow", (s & 0x0008) != 0);
}
#define IAS(fn, key) PROP(fn) { UNUSED_ARGS; (void)d; ias(zcl, len, key, st); }
IAS(p_ias_contact, "contact")
IAS(p_ias_gas, "gas")
IAS(p_ias_occupancy, "occupancy")
IAS(p_ias_smoke, "smoke")
IAS(p_ias_water, "waterLeak")
IAS(p_ias_vibration, "vibration")
IAS(p_ias_rain, "rain")
IAS(p_ias_alarm, "alarm")

const zb_prop_entry_t zb_props_common[] = {
    { "batteryVoltage", p_battery_voltage, ZCL_POWER_CFG },
    { "batteryPercentage", p_battery_percentage, ZCL_POWER_CFG },
    { "deviceTemperature", p_device_temperature, ZCL_DEVICE_TEMP },
    { "status", p_status, ZCL_ON_OFF },
    { "level", p_level, ZCL_LEVEL },
    { "analogInput", p_analog_input, ZCL_ANALOG_INPUT },
    { "coverPosition", p_cover_position, ZCL_WINDOW_COVERING },
    { "thermostat", p_thermostat, ZCL_THERMOSTAT },
    { "colorHS", p_color_hs, ZCL_COLOR },
    { "colorXY", p_color_xy, ZCL_COLOR },
    { "colorTemperature", p_color_temperature, ZCL_COLOR },
    { "colorMode", p_color_mode, ZCL_COLOR },
    { "illuminance", p_illuminance, ZCL_ILLUMINANCE },
    { "temperature", p_temperature, ZCL_TEMPERATURE },
    { "pressure", p_pressure, ZCL_PRESSURE },
    { "flow", p_flow, 0x0404 },
    { "humidity", p_humidity, ZCL_HUMIDITY },
    { "occupancy", p_occupancy, ZCL_OCCUPANCY },
    { "occupancyTimeout", p_occupancy_timeout, ZCL_OCCUPANCY },
    { "moisture", p_moisture, 0x0408 },
    { "co2", p_co2, ZCL_CO2 },
    { "pm25", p_pm25, ZCL_PM25 },
    { "voc", p_voc, 0x042E },
    { "energy", p_energy, ZCL_METERING },
    { "voltage", p_voltage, ZCL_ELECTRICAL },
    { "current", p_current, ZCL_ELECTRICAL },
    { "power", p_power, ZCL_ELECTRICAL },
    { "frequency", p_frequency, ZCL_ELECTRICAL },
    { "powerFactor", p_power_factor, ZCL_ELECTRICAL },
    { "childLock", p_child_lock, 0x0204 },
    { "scene", p_scene, 0x0005 },
    { "statusAction", p_status_action, ZCL_ON_OFF },
    { "levelAction", p_level_action, ZCL_LEVEL },
    { "coverAction", p_cover_action, ZCL_WINDOW_COVERING },
    { "colorAction", p_color_action, ZCL_COLOR },
    { "powerOnStatus", p_power_on_status, ZCL_ON_OFF },
    { "switchType", p_switch_type, 0x0007 },
    { "iasContact", p_ias_contact, ZCL_IAS_ZONE },
    { "iasGas", p_ias_gas, ZCL_IAS_ZONE },
    { "iasOccupancy", p_ias_occupancy, ZCL_IAS_ZONE },
    { "iasSmoke", p_ias_smoke, ZCL_IAS_ZONE },
    { "iasWaterLeak", p_ias_water, ZCL_IAS_ZONE },
    { "iasVibration", p_ias_vibration, ZCL_IAS_ZONE },
    { "iasRain", p_ias_rain, ZCL_IAS_ZONE },
    { "iasAlarm", p_ias_alarm, ZCL_IAS_ZONE },
    { NULL, NULL, 0 },
};
