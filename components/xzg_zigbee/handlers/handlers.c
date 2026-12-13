// Property/action registry + dispatch (line D). See include/zb_handlers.h
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "handlers_priv.h"
#include "zb_power.h"

static zb_tx_fn s_tx;
static zb_desc_opt_fn s_desc_opt;
static const char *s_cur_key;
static uint8_t s_tsn = 1;
static uint8_t s_cur_ep; // endpoint of the frame being parsed: options "<key>_<ep>" win (homed per-endpoint options)
static void rst_arm(const zb_device_t *d, const char *key, const char *base, uint8_t ep);

void zb_handlers_set_tx(zb_tx_fn fn) { s_tx = fn; }
void zb_handlers_set_desc_opt(zb_desc_opt_fn fn) { s_desc_opt = fn; }
const char *zb_handlers_cur_key(void) { return s_cur_key ? s_cur_key : ""; }
uint8_t zbh_tsn(void) { return s_tsn++; }

static const zb_prop_entry_t *const s_ptabs[] = { zb_props_common, zb_props_tuya, zb_props_lumi };
static const zb_action_entry_t *const s_atabs[] = { zb_actions_common, zb_actions_tuya, zb_actions_lumi };

static const zb_prop_entry_t *prop_entry(const char *name)
{
    if (!name) return NULL;
    for (size_t t = 0; t < sizeof(s_ptabs) / sizeof(s_ptabs[0]); t++)
        for (const zb_prop_entry_t *e = s_ptabs[t]; e->name; e++)
            if (!strcmp(e->name, name)) return e;
    return NULL;
}

static const zb_action_entry_t *action_entry(const char *name)
{
    if (!name) return NULL;
    for (size_t t = 0; t < sizeof(s_atabs) / sizeof(s_atabs[0]); t++)
        for (const zb_action_entry_t *e = s_atabs[t]; e->name; e++)
            if (!strcmp(e->name, name)) return e;
    return NULL;
}

zb_prop_fn zb_prop_find(const char *name) { const zb_prop_entry_t *e = prop_entry(name); return e ? e->fn : NULL; }
zb_action_fn zb_action_find(const char *name) { const zb_action_entry_t *e = action_entry(name); return e ? e->fn : NULL; }

// ---- options ----
static const cJSON *opt_raw(const zb_device_t *d, const char *key)
{
    const cJSON *v = d && d->options ? cJSON_GetObjectItemCaseSensitive(d->options, key) : NULL;
    if (!v && s_desc_opt && d)
    {
        const cJSON *o = s_desc_opt(d);
        if (o) v = cJSON_GetObjectItemCaseSensitive(o, key);
    }
    return v;
}
const cJSON *zbh_opt(const zb_device_t *d, const char *key)
{
    if (s_cur_ep)
    {
        char k[64];
        snprintf(k, sizeof(k), "%s_%u", key, s_cur_ep);
        const cJSON *v = opt_raw(d, k);
        if (v) return v;
    }
    return opt_raw(d, key);
}
const cJSON *zbh_opt_sub(const zb_device_t *d, const char *name, const char *key)
{
    const cJSON *o = zbh_opt(d, name);
    return cJSON_IsObject(o) ? cJSON_GetObjectItemCaseSensitive(o, key) : NULL;
}
double zbh_opt_num(const zb_device_t *d, const char *key, double def)
{
    double v;
    return zbh_num(zbh_opt(d, key), &v) ? v : def;
}
double zbh_opt_sub_num(const zb_device_t *d, const char *name, const char *key, double def)
{
    double v;
    return zbh_num(zbh_opt_sub(d, name, key), &v) ? v : def;
}
bool zbh_opt_bool(const zb_device_t *d, const char *key) { return cJSON_IsTrue(zbh_opt(d, key)); }

// ---- state writers ----
double zbh_round(double v, int decimals)
{
    double m = pow(10, decimals);
    return round(v * m) / m;
}
static void put(cJSON *st, const char *key, cJSON *v)
{
    if (cJSON_GetObjectItemCaseSensitive(st, key)) cJSON_ReplaceItemInObjectCaseSensitive(st, key, v);
    else cJSON_AddItemToObject(st, key, v);
}
void zbh_set_num(cJSON *st, const char *key, double v) { put(st, key, cJSON_CreateNumber(zbh_round(v, 3))); }
void zbh_set_str(cJSON *st, const char *key, const char *v) { put(st, key, cJSON_CreateString(v)); }
void zbh_set_bool(cJSON *st, const char *key, bool v) { put(st, key, cJSON_CreateBool(v)); }

// ---- attribute iteration ----
typedef struct { zb_device_t *d; uint16_t attr; zbh_num_cb cb; cJSON *st; } attr_ctx_t;
static void attr_cb(const zcl_attr_t *a, void *arg)
{
    attr_ctx_t *c = arg;
    if (c->attr != 0xFFFF && a->id != c->attr) return;
    double v = 0;
    if (!zcl_value_num(a->type, a->val, a->vlen, &v)) v = NAN; // non numeric: handler may use a->val
    c->cb(c->d, a->id, v, a, c->st);
}
int zbh_attrs(zb_device_t *d, const uint8_t *zcl, uint16_t len, uint16_t attr, zbh_num_cb cb, cJSON *st)
{
    zcl_frame_t f;
    if (!zcl_parse(zcl, len, &f)) return 0;
    attr_ctx_t c = { d, attr, cb, st };
    return zcl_foreach_attr(&f, attr_cb, &c);
}

// ---- TX ----
int zbh_send_raw(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len)
{
    if (!s_tx || !len) return -1;
    return s_tx(d, ep, cluster, zcl, len) == 0 ? 0 : -1;
}
int zbh_send_cmd(zb_device_t *d, uint8_t ep, uint16_t cluster, uint16_t manuf, uint8_t cmd, const uint8_t *pl, uint16_t plen)
{
    uint8_t buf[96];
    uint16_t n = zcl_build_cmd(buf, sizeof(buf), true, manuf, zbh_tsn(), cmd, pl, plen);
    return n ? zbh_send_raw(d, ep, cluster, buf, n) : -1;
}
int zbh_send_write(zb_device_t *d, uint8_t ep, uint16_t cluster, uint16_t manuf, uint16_t attr, uint8_t type, const void *val, uint16_t vlen)
{
    uint8_t buf[96];
    uint16_t n = zcl_build_write(buf, sizeof(buf), manuf, zbh_tsn(), attr, type, val, vlen);
    return n ? zbh_send_raw(d, ep, cluster, buf, n) : -1;
}

// ---- value helpers ----
bool zbh_num(const cJSON *v, double *out)
{
    if (cJSON_IsNumber(v)) { *out = v->valuedouble; return true; }
    if (cJSON_IsBool(v)) { *out = cJSON_IsTrue(v) ? 1 : 0; return true; }
    if (cJSON_IsString(v) && v->valuestring[0])
    {
        char *end;
        double x = strtod(v->valuestring, &end);
        if (*end == 0) { *out = x; return true; }
    }
    return false;
}
int zbh_enum_index(const cJSON *v, const char *const *list)
{
    int n = 0;
    while (list[n]) n++;
    if (cJSON_IsString(v))
    {
        for (int i = 0; i < n; i++) if (!strcmp(list[i], v->valuestring)) return i;
        return -1;
    }
    if (cJSON_IsNumber(v) && v->valueint >= 0 && v->valueint < n) return v->valueint;
    return -1;
}

// ---- color (sRGB, D65) ----
static double gamma_enc(double c) { return c <= 0.0031308 ? 12.92 * c : 1.055 * pow(c, 1 / 2.4) - 0.055; }
static double gamma_dec(double c) { return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }
static uint8_t clamp8(double v) { v = round(v * 255); return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
void zbh_xy_to_rgb(double x, double y, uint8_t rgb[3])
{
    if (y <= 0) { rgb[0] = rgb[1] = rgb[2] = 0; return; }
    double Y = 1, X = Y / y * x, Z = Y / y * (1 - x - y);
    double r = X * 3.2406 - Y * 1.5372 - Z * 0.4986, g = -X * 0.9689 + Y * 1.8758 + Z * 0.0415, b = X * 0.0557 - Y * 0.2040 + Z * 1.0570;
    if (r < 0) r = 0;
    if (g < 0) g = 0;
    if (b < 0) b = 0;
    double m = fmax(r, fmax(g, b));
    if (m > 0) { r /= m; g /= m; b /= m; }
    rgb[0] = clamp8(gamma_enc(r)); rgb[1] = clamp8(gamma_enc(g)); rgb[2] = clamp8(gamma_enc(b));
}
void zbh_rgb_to_xy(const uint8_t rgb[3], double *x, double *y)
{
    double r = gamma_dec(rgb[0] / 255.0), g = gamma_dec(rgb[1] / 255.0), b = gamma_dec(rgb[2] / 255.0);
    double X = r * 0.4124 + g * 0.3576 + b * 0.1805, Y = r * 0.2126 + g * 0.7152 + b * 0.0722, Z = r * 0.0193 + g * 0.1192 + b * 0.9505;
    double s = X + Y + Z;
    if (s <= 0) { *x = 0.3127; *y = 0.3290; return; } // white point
    *x = X / s; *y = Y / s;
}
void zbh_hs_to_rgb(double h, double s, uint8_t rgb[3])
{
    h = fmod(h, 360) / 60;
    int i = (int)h;
    double f = h - i, p = 1 - s, q = 1 - s * f, t = 1 - s * (1 - f), r, g, b;
    switch (i)
    {
    case 0: r = 1; g = t; b = p; break;
    case 1: r = q; g = 1; b = p; break;
    case 2: r = p; g = 1; b = t; break;
    case 3: r = p; g = q; b = 1; break;
    case 4: r = t; g = p; b = 1; break;
    default: r = 1; g = p; b = q; break;
    }
    rgb[0] = clamp8(r); rgb[1] = clamp8(g); rgb[2] = clamp8(b);
}
void zbh_rgb_to_hs(const uint8_t rgb[3], double *h, double *s)
{
    double r = rgb[0] / 255.0, g = rgb[1] / 255.0, b = rgb[2] / 255.0, mx = fmax(r, fmax(g, b)), mn = fmin(r, fmin(g, b)), dl = mx - mn;
    *s = mx > 0 ? dl / mx : 0;
    if (dl == 0) *h = 0;
    else if (mx == r) *h = 60 * fmod((g - b) / dl, 6);
    else if (mx == g) *h = 60 * ((b - r) / dl + 2);
    else *h = 60 * ((r - g) / dl + 4);
    if (*h < 0) *h += 360;
}

// ---- generic mode (§3.3): homed DeviceList::recognizeDevice() (device.cpp), one table for every consumer ----
// Per in-cluster of an endpoint: properties (state), bind, reportings (homed reporting.h) and exposes
// (homed-common expose.json names). when: battery/mains-only clusters as in homed (batteryPowered()).
#define L(...) (const char *const[]){ __VA_ARGS__, NULL }
#define R(a, t, mn, mx, ch) { a, t, mn, mx, ch }
static const zb_generic_t s_generic[] = {
    { ZCL_POWER_CFG, ZB_GEN_BATTERY, L("batteryPercentage"), L("battery"), 1, 1, { R(0x0021, 0x20, 60, 3600, 0) } },
    { ZCL_ON_OFF, ZB_GEN_MAINS, L("status", "statusAction"), L("switch"), 1, 1, { R(0x0000, 0x10, 0, 600, 0) } }, // "light": zb_generic_light()
    { ZCL_LEVEL, ZB_GEN_MAINS, L("level", "levelAction"), NULL, 1, 1, { R(0x0000, 0x20, 0, 600, 0) } },          // part of the light
    { ZCL_ANALOG_INPUT, ZB_GEN_ANY, L("analogInput"), L("analogInput"), 1, 1, { R(0x0055, 0x39, 10, 3600, 0) } },
    { ZCL_WINDOW_COVERING, ZB_GEN_ANY, L("coverPosition", "coverAction"), L("cover"), 1, 1, { R(0x0008, 0x20, 1, 3600, 0) } },
    { ZCL_THERMOSTAT, ZB_GEN_ANY, L("thermostat"), L("thermostat"), 1, 2, { R(0x0000, 0x29, 1, 3600, 0), R(0x0012, 0x29, 1, 3600, 0) } },
    { ZCL_COLOR, ZB_GEN_MAINS, L("colorXY", "colorTemperature", "colorMode", "colorAction"), NULL, 1, 0, { R(0, 0, 0, 0, 0) } }, // part of the light
    { ZCL_ILLUMINANCE, ZB_GEN_ANY, L("illuminance"), L("illuminance"), 1, 1, { R(0x0000, 0x21, 10, 3600, 10) } },
    { ZCL_TEMPERATURE, ZB_GEN_ANY, L("temperature"), L("temperature"), 1, 1, { R(0x0000, 0x29, 10, 3600, 10) } },
    { ZCL_PRESSURE, ZB_GEN_ANY, L("pressure"), L("pressure"), 1, 1, { R(0x0000, 0x29, 10, 3600, 10) } },
    { ZCL_HUMIDITY, ZB_GEN_ANY, L("humidity"), L("humidity"), 1, 1, { R(0x0000, 0x21, 10, 3600, 10) } },
    { ZCL_OCCUPANCY, ZB_GEN_ANY, L("occupancy"), L("occupancy"), 1, 1, { R(0x0000, 0x18, 0, 600, 0) } },
    { 0x0408, ZB_GEN_ANY, L("moisture"), L("moisture"), 1, 1, { R(0x0000, 0x21, 10, 3600, 10) } },
    { ZCL_CO2, ZB_GEN_ANY, L("co2"), L("co2"), 1, 1, { R(0x0000, 0x39, 10, 3600, 0) } },
    { ZCL_PM25, ZB_GEN_ANY, L("pm25"), L("pm25"), 1, 1, { R(0x0000, 0x39, 10, 3600, 0) } },
    { 0x042E, ZB_GEN_ANY, L("voc"), L("voc"), 1, 1, { R(0x0000, 0x39, 10, 3600, 0) } },
    { ZCL_METERING, ZB_GEN_ANY, L("energy"), L("energy"), 1, 1, { R(0x0000, 0x25, 10, 600, 0) } },
    { ZCL_ELECTRICAL, ZB_GEN_ANY, L("voltage", "current", "power"), L("voltage", "current", "power"), 1, 3,
      { R(0x0505, 0x21, 10, 600, 0), R(0x0508, 0x21, 10, 600, 0), R(0x050B, 0x29, 10, 600, 0) } },
    // zoneType is not read by our interview: homed default branch (alarm) + batteryLow/tamper; enrolment, no bind
    { ZCL_IAS_ZONE, ZB_GEN_ANY, L("iasAlarm"), L("alarm", "batteryLow", "tamper"), 0, 0, { R(0, 0, 0, 0, 0) } },
    { ZCL_TUYA, ZB_GEN_ANY, L("tuyaDataPoints"), NULL, 0, 0, { R(0, 0, 0, 0, 0) } },
    { ZCL_LUMI, ZB_GEN_ANY, L("lumiData"), NULL, 0, 0, { R(0, 0, 0, 0, 0) } },
};
static bool gen_battery(const zb_device_t *d) { return zb_ps_battery((uint8_t)zbh_opt_num(d, "powerSource", d->power_source)); }
const zb_generic_t *zb_generic_find(const zb_device_t *d, uint16_t cluster)
{
    for (size_t i = 0; i < sizeof(s_generic) / sizeof(s_generic[0]); i++)
    {
        const zb_generic_t *g = &s_generic[i];
        if (g->cluster != cluster) continue;
        if (d && g->when == ZB_GEN_BATTERY && !gen_battery(d)) return NULL;
        if (d && g->when == ZB_GEN_MAINS && gen_battery(d)) return NULL;
        return g;
    }
    return NULL;
}
bool zb_generic_light(const zb_device_t *d) // homed recognizeLight(): any endpoint with level or color in-cluster
{
    for (int i = 0; d && i < d->n_ep; i++)
        for (int j = 0; d->ep[i].in && j < d->ep[i].n_in; j++)
            if (d->ep[i].in[j] == ZCL_LEVEL || d->ep[i].in[j] == ZCL_COLOR) return true;
    return false;
}
const char *const *zb_handlers_generic_props(uint16_t cluster)
{
    const zb_generic_t *g = zb_generic_find(NULL, cluster);
    return g ? g->props : NULL;
}

// ---- endpoint helpers ----
static bool ep_has(const zb_endpoint_t *e, uint16_t cluster)
{
    for (int i = 0; i < e->n_in; i++) if (e->in && e->in[i] == cluster) return true;
    for (int i = 0; i < e->n_out; i++) if (e->out && e->out[i] == cluster) return true;
    return false;
}
static bool multi_ep(const zb_device_t *d, uint16_t cluster)
{
    const cJSON *o = zbh_opt(d, "multiEp");
    if (cJSON_IsBool(o)) return cJSON_IsTrue(o);
    int n = 0;
    for (int i = 0; i < d->n_ep; i++) if (ep_has(&d->ep[i], cluster)) n++;
    return n > 1;
}
static uint8_t first_ep(const zb_device_t *d, uint16_t cluster)
{
    for (int i = 0; i < d->n_ep; i++) if (ep_has(&d->ep[i], cluster)) return d->ep[i].ep;
    return d->n_ep ? d->ep[0].ep : 1;
}
static bool is_event_key(const char *k)
{
    return !strncmp(k, "action", 6) || !strncmp(k, "event", 5) || !strncmp(k, "scene", 5);
}

int zb_handlers_rx(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len, const char *const *props)
{
    if (!d || !zcl) return 0;
    const zb_generic_t *gen = props ? NULL : zb_generic_find(d, cluster);
    const char *const *list = props ? props : gen ? gen->props : NULL;
    if (!list) return 0;
    cJSON *tmp = cJSON_CreateObject();
    s_cur_ep = ep;
    for (; *list; list++)
    {
        const zb_prop_entry_t *e = prop_entry(*list);
        if (!e) continue;
        if (e->cluster != 0xFFFF && e->cluster != cluster) continue;
        e->fn(d, ep, cluster, zcl, len, tmp);
    }
    s_cur_ep = 0;
    if (!d->state) d->state = cJSON_CreateObject();
    bool sfx = multi_ep(d, cluster);
    int changed = 0;
    cJSON *it = tmp->child;
    while (it)
    {
        cJSON *next = it->next;
        char key[48];
        if (sfx) snprintf(key, sizeof(key), "%s_%u", it->string, ep);
        else snprintf(key, sizeof(key), "%s", it->string);
        cJSON *old = cJSON_GetObjectItemCaseSensitive(d->state, key);
        bool ev = is_event_key(it->string);
        if (ev || !old || !cJSON_Compare(old, it, true))
        {
            changed++;
            cJSON *v = cJSON_Duplicate(it, true);
            put(d->state, key, v);
        }
        if (!ev) rst_arm(d, key, it->string, ep);
        it = next;
    }
    cJSON_Delete(tmp);
    return changed;
}

// ---- property reset timers: homed option "<property>ResetTimeout" (seconds) for ANY property (device.cpp
// setTimeout, updateEndpoints -> resetValue). Every report touching the key re-arms it (zigbee.cpp setTime).
#define RST_SLOTS 32
static struct { uint64_t ieee; uint32_t due; char key[32]; } s_rst[RST_SLOTS];
static uint32_t s_now;
// homed resetValue() where the property name differs from the state key or the value is not "false"
typedef struct { const char *prop, *key, *val; } rst_map_t; // val NULL = false
static const rst_map_t s_rst_map[] = { { "lumiData", "occupancy", NULL }, { "warning", "sirenMode", "stop" }, { "warning", "strobe", NULL }, { NULL, NULL, NULL } };
static void split_key(const char *k, char *base, size_t bs, uint8_t *ep);

static double opt_ep_num(const zb_device_t *d, const char *name, uint8_t ep) // "<name>_<ep>" first (homed per-endpoint options)
{
    char k[64];
    double v;
    if (ep) { snprintf(k, sizeof(k), "%s_%u", name, ep); if (zbh_num(zbh_opt(d, k), &v)) return v; }
    return zbh_opt_num(d, name, 0);
}
static uint32_t rst_timeout(const zb_device_t *d, const char *base, uint8_t ep)
{
    char k[64];
    snprintf(k, sizeof(k), "%sResetTimeout", base);
    double t = opt_ep_num(d, k, ep);
    for (const rst_map_t *m = s_rst_map; !(t > 0) && m->prop; m++)
        if (!strcmp(m->key, base)) { snprintf(k, sizeof(k), "%sResetTimeout", m->prop); t = opt_ep_num(d, k, ep); }
    return t > 0 ? (uint32_t)(t * 1000) : 0;
}
static const char *rst_val(const char *base)
{
    for (const rst_map_t *m = s_rst_map; m->prop; m++)
        if (!strcmp(m->key, base)) return m->val;
    return NULL;
}
static bool rst_active(const cJSON *v, const char *base) // value is not the reset value yet
{
    const char *rv = rst_val(base);
    if (rv) return cJSON_IsString(v) && strcmp(v->valuestring, rv);
    return cJSON_IsTrue(v);
}
static int rst_find(uint64_t ieee, const char *key)
{
    for (int i = 0; i < RST_SLOTS; i++)
        if (s_rst[i].ieee == ieee && !strcmp(s_rst[i].key, key)) return i;
    return -1;
}
static void rst_arm(const zb_device_t *d, const char *key, const char *base, uint8_t ep)
{
    uint32_t ms = rst_timeout(d, base, ep);
    int i = rst_find(d->ieee, key);
    if (!ms) { if (i >= 0) s_rst[i].ieee = 0; return; }
    for (int j = 0; i < 0 && j < RST_SLOTS; j++)
        if (!s_rst[j].ieee) i = j;
    if (i < 0) return;
    s_rst[i].ieee = d->ieee;
    s_rst[i].due = s_now + ms;
    snprintf(s_rst[i].key, sizeof(s_rst[i].key), "%s", key);
}
uint32_t zb_handlers_reset_timeout_ms(const zb_device_t *d, const char *key)
{
    char base[40];
    uint8_t ep = 0;
    split_key(key, base, sizeof(base), &ep);
    return d ? rst_timeout(d, base, ep) : 0;
}
void zb_handlers_reset_restore(const zb_device_t *d)
{
    if (!d || !d->state) return;
    for (const cJSON *it = d->state->child; it; it = it->next)
    {
        char base[40];
        uint8_t ep = 0;
        split_key(it->string, base, sizeof(base), &ep);
        if (rst_active(it, base) && rst_find(d->ieee, it->string) < 0) rst_arm(d, it->string, base, ep);
    }
}
int zb_handlers_reset_due(uint32_t now, uint64_t *ieee, char *key, size_t ks)
{
    s_now = now;
    for (int i = 0; i < RST_SLOTS; i++)
        if (s_rst[i].ieee && (int32_t)(now - s_rst[i].due) >= 0)
        {
            *ieee = s_rst[i].ieee;
            snprintf(key, ks, "%s", s_rst[i].key);
            s_rst[i].ieee = 0;
            return 1;
        }
    return 0;
}
bool zb_handlers_reset_apply(zb_device_t *d, const char *key)
{
    cJSON *v = d && d->state ? cJSON_GetObjectItemCaseSensitive(d->state, key) : NULL;
    char base[40];
    uint8_t ep = 0;
    split_key(key, base, sizeof(base), &ep);
    if (!v || !rst_active(v, base)) return false;
    const char *rv = rst_val(base);
    put(d->state, key, rv ? cJSON_CreateString(rv) : cJSON_CreateFalse());
    return true;
}
void zb_handlers_reset_forget(uint64_t ieee)
{
    for (int i = 0; i < RST_SLOTS; i++)
        if (s_rst[i].ieee == ieee) s_rst[i].ieee = 0;
}

// key "level_2" -> base "level", ep 2
static void split_key(const char *k, char *base, size_t bs, uint8_t *ep)
{
    snprintf(base, bs, "%s", k);
    char *u = strrchr(base, '_');
    if (u && u[1])
    {
        char *end;
        long n = strtol(u + 1, &end, 10);
        if (*end == 0 && n > 0 && n < 241) { *u = 0; *ep = (uint8_t)n; }
    }
}
static bool keys_have(const char *keys, const char *k)
{
    size_t kl = strlen(k);
    for (const char *p = keys; p && *p;)
    {
        const char *bar = strchr(p, '|');
        size_t l = bar ? (size_t)(bar - p) : strlen(p);
        if (l == kl && !strncmp(p, k, l)) return true;
        p = bar ? bar + 1 : NULL;
    }
    return false;
}
// generic: key -> action name
static const char *const s_generic_actions[] = { "status", "level", "colorXY", "colorTemperature", "coverStatus", "coverPosition",
                                                 "thermostat", "occupancyTimeout", "childLock", "powerOnStatus", "switchType", NULL };

int zb_handlers_set(zb_device_t *d, uint8_t ep, const cJSON *values, const char *const *actions)
{
    if (!d || !cJSON_IsObject(values)) return -1;
    int sent = 0, tried = 0;
    for (const cJSON *it = values->child; it; it = it->next)
    {
        char base[40];
        uint8_t kep = ep;
        split_key(it->string, base, sizeof(base), &kep);
        const zb_action_entry_t *found = NULL, *wild = NULL;
        for (const char *const *a = actions ? actions : s_generic_actions; *a && !found; a++)
        {
            const zb_action_entry_t *e = action_entry(*a);
            if (!e) continue;
            if (!strcmp(e->keys, "*")) { if (!wild) wild = e; }
            else if (keys_have(e->keys, base)) found = e;
        }
        if (found)
        {
            tried++;
            s_cur_key = base;
            s_cur_ep = kep ? kep : first_ep(d, found->cluster);
            if (found->fn(d, s_cur_ep, it) == 0) sent++;
        }
        else if (wild) // e.g. tuyaDataPoints: full key ("status_2") is the data point name, ep = default
        {
            tried++;
            s_cur_key = it->string;
            if (wild->fn(d, ep ? ep : first_ep(d, wild->cluster), it) == 0) sent++;
        }
        s_cur_key = NULL;
        s_cur_ep = 0;
    }
    return tried ? sent : -1;
}
