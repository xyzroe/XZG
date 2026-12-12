// Property/action registry + dispatch (line D). See include/zb_handlers.h
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "handlers_priv.h"

static zb_tx_fn s_tx;
static zb_desc_opt_fn s_desc_opt;
static const char *s_cur_key;
static uint8_t s_tsn = 1;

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
const cJSON *zbh_opt(const zb_device_t *d, const char *key)
{
    const cJSON *v = d && d->options ? cJSON_GetObjectItemCaseSensitive(d->options, key) : NULL;
    if (!v && s_desc_opt && d)
    {
        const cJSON *o = s_desc_opt(d);
        if (o) v = cJSON_GetObjectItemCaseSensitive(o, key);
    }
    return v;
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

// ---- generic mode (§3.3) ----
typedef struct { uint16_t cluster; const char *const *props; } generic_t;
#define L(...) (const char *const[]){ __VA_ARGS__, NULL }
static const generic_t s_generic[] = {
    { ZCL_POWER_CFG, L("batteryPercentage") },
    { ZCL_ON_OFF, L("status", "statusAction") },
    { ZCL_LEVEL, L("level", "levelAction") },
    { ZCL_ANALOG_INPUT, L("analogInput") },
    { ZCL_WINDOW_COVERING, L("coverPosition", "coverAction") },
    { ZCL_THERMOSTAT, L("thermostat") },
    { ZCL_COLOR, L("colorXY", "colorTemperature", "colorMode", "colorAction") },
    { ZCL_ILLUMINANCE, L("illuminance") },
    { ZCL_TEMPERATURE, L("temperature") },
    { ZCL_PRESSURE, L("pressure") },
    { ZCL_HUMIDITY, L("humidity") },
    { ZCL_OCCUPANCY, L("occupancy") },
    { ZCL_CO2, L("co2") },
    { ZCL_PM25, L("pm25") },
    { ZCL_IAS_ZONE, L("iasAlarm") },
    { ZCL_METERING, L("energy") },
    { ZCL_ELECTRICAL, L("voltage", "current", "power") },
    { ZCL_TUYA, L("tuyaDataPoints") },
    { ZCL_LUMI, L("lumiData") },
};
const char *const *zb_handlers_generic_props(uint16_t cluster)
{
    for (size_t i = 0; i < sizeof(s_generic) / sizeof(s_generic[0]); i++)
        if (s_generic[i].cluster == cluster) return s_generic[i].props;
    return NULL;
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
    const char *const *list = props ? props : zb_handlers_generic_props(cluster);
    if (!list) return 0;
    cJSON *tmp = cJSON_CreateObject();
    for (; *list; list++)
    {
        const zb_prop_entry_t *e = prop_entry(*list);
        if (!e) continue;
        if (e->cluster != 0xFFFF && e->cluster != cluster) continue;
        e->fn(d, ep, cluster, zcl, len, tmp);
    }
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
        it = next;
    }
    cJSON_Delete(tmp);
    return changed;
}

static bool occ_key(const cJSON *it) { return it->string && !strncmp(it->string, "occupancy", 9) && (!it->string[9] || it->string[9] == '_'); }

uint32_t zb_handlers_occupancy_reset_ms(const zb_device_t *d)
{
    if (!d || !d->state) return 0;
    double t = zbh_opt_num(d, "occupancyResetTimeout", 0);
    if (!(t > 0)) return 0;
    for (const cJSON *it = d->state->child; it; it = it->next)
        if (occ_key(it) && cJSON_IsTrue(it)) return (uint32_t)(t * 1000);
    return 0;
}

int zb_handlers_occupancy_clear(zb_device_t *d)
{
    int n = 0;
    if (!d || !d->state) return 0;
    for (cJSON *it = d->state->child; it; it = it->next)
        if (occ_key(it) && cJSON_IsTrue(it)) { it->type = cJSON_False; n++; }
    return n;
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
            if (found->fn(d, kep ? kep : first_ep(d, found->cluster), it) == 0) sent++;
        }
        else if (wild) // e.g. tuyaDataPoints: full key ("status_2") is the data point name, ep = default
        {
            tried++;
            s_cur_key = it->string;
            if (wild->fn(d, ep ? ep : first_ep(d, wild->cluster), it) == 0) sent++;
        }
        s_cur_key = NULL;
    }
    return tried ? sent : -1;
}
