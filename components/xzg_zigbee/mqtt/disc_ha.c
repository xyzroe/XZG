// HA MQTT discovery for the local Zigbee coordinator (line E), docs/ZIGBEE_INTERFACES.md §5.
//
// One retained config per entity on <prefix>/<component>/<ieee>/<key>/config. Each config points HA at the
// topics that zb_mqtt.c already serves (state / avail / set) and extracts its value with a template, so no
// second state format exists. IDF-free like zb_mqtt.c: publishing goes through zb_disc_io_t.
// zb_expose_list() serves every discovery implementation (disc_homed.c later uses it too).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "zb_disc.h"
#include "zb_lib.h"
#include "zb_mqtt.h"
#include "zb_handlers.h"

// ---------------------------------------------------------------- exposes
static const char *sfield2(const cJSON *a, const cJSON *b, const char *k)
{
    const cJSON *v = a ? cJSON_GetObjectItemCaseSensitive(a, k) : NULL;
    if (!cJSON_IsString(v))
        v = b ? cJSON_GetObjectItemCaseSensitive(b, k) : NULL;
    return cJSON_IsString(v) ? v->valuestring : NULL;
}
static double nfield2(const cJSON *a, const cJSON *b, const char *k)
{
    const cJSON *v = a ? cJSON_GetObjectItemCaseSensitive(a, k) : NULL;
    if (!cJSON_IsNumber(v))
        v = b ? cJSON_GetObjectItemCaseSensitive(b, k) : NULL;
    return cJSON_IsNumber(v) ? v->valuedouble : 0;
}

// homed "special" exposes: the type is the name itself, the state keys come from its handlers
static bool special_type(const char *t)
{
    return !strcmp(t, "switch") || !strcmp(t, "light") || !strcmp(t, "cover") || !strcmp(t, "thermostat") || !strcmp(t, "lock");
}

static bool ep_has(const zb_endpoint_t *e, uint16_t c)
{
    for (int j = 0; e->in && j < e->n_in; j++) if (e->in[j] == c) return true;
    for (int j = 0; e->out && j < e->n_out; j++) if (e->out[j] == c) return true;
    return false;
}

// description mode: "e" of §3.1, metadata from "o" (device options win over the description)
static void list_desc(const zb_device_t *d, const zb_desc_t *ds, zb_expose_cb_t cb, void *arg)
{
    const cJSON *multi = d->options ? cJSON_GetObjectItemCaseSensitive(d->options, "multiEp") : NULL;
    bool multi_ep = zb_fmt_multi_ep(ds) || cJSON_IsTrue(multi);
    for (uint16_t i = 0; i < ds->n_exp; i++)
    {
        zb_expose_t x;
        memset(&x, 0, sizeof(x));
        x.name = ds->exp[i].name;
        x.ep = ds->exp[i].ep;
        x.multi = multi_ep;
        zb_fmt_key(x.key, sizeof(x.key), x.name, x.ep, multi_ep);
        const cJSON *own = d->options ? cJSON_GetObjectItemCaseSensitive(d->options, x.key) : NULL;
        const cJSON *md = cJSON_GetObjectItemCaseSensitive(ds->options, x.key);
        if (!cJSON_IsObject(md) && strcmp(x.key, x.name))
            md = cJSON_GetObjectItemCaseSensitive(ds->options, x.name);
        if (cJSON_IsObject(own) || cJSON_IsObject(md))
            x.opt = cJSON_IsObject(md) ? md : own;
        x.unit = sfield2(own, md, "unit");
        x.cls = sfield2(own, md, "class");
        x.access = sfield2(own, md, "access");
        x.state = sfield2(own, md, "state");
        x.type = sfield2(own, md, "type");
        if (!x.type)
            x.type = special_type(x.name) ? x.name : (x.unit || x.cls) ? "sensor" : NULL;
        if (x.type && !x.access)
            x.access = !strcmp(x.type, "sensor") || !strcmp(x.type, "binary") ? "r" : "rw";
        x.min = nfield2(own, md, "min");
        x.max = nfield2(own, md, "max");
        x.step = nfield2(own, md, "step");
        cb(d, &x, arg);
    }
}

// generic mode (§3.3): exposes of the shared generic table (zb_generic_find = homed recognizeDevice), metadata
// as homed-common expose.json; the special objects (switch/light/cover/thermostat) carry no unit.
typedef struct { const char *name, *unit, *cls, *state, *type; } gmeta_t;
static const gmeta_t g_meta[] = {
    { "battery", "%", "battery", "measurement", "sensor" }, { "analogInput", NULL, NULL, NULL, "sensor" },
    { "illuminance", "lx", "illuminance", "measurement", "sensor" }, { "temperature", "°C", "temperature", "measurement", "sensor" },
    { "pressure", "kPa", "pressure", "measurement", "sensor" }, { "humidity", "%", "humidity", "measurement", "sensor" },
    { "moisture", "%", "moisture", "measurement", "sensor" }, { "co2", "ppm", "carbon_dioxide", "measurement", "sensor" },
    { "pm25", "µg/m³", "pm25", "measurement", "sensor" }, { "voc", "ppb", "volatile_organic_compounds_parts", "measurement", "sensor" },
    { "energy", "kWh", "energy", "increasing", "sensor" }, { "voltage", "V", "voltage", "measurement", "sensor" },
    { "current", "A", "current", "measurement", "sensor" }, { "power", "W", "power", "measurement", "sensor" },
    { "occupancy", NULL, "occupancy", NULL, "binary" }, { "alarm", NULL, NULL, NULL, "binary" },
    { "batteryLow", NULL, "battery", NULL, "binary" }, { "tamper", NULL, "tamper", NULL, "binary" },
};
static const gmeta_t *gmeta(const char *name)
{
    for (size_t i = 0; i < sizeof(g_meta) / sizeof(g_meta[0]); i++)
        if (!strcmp(g_meta[i].name, name)) return &g_meta[i];
    return NULL;
}

void zb_expose_list(const zb_device_t *d, zb_expose_cb_t cb, void *arg)
{
    if (!d || !cb)
        return;
    if (d->desc)
    {
        list_desc(d, (const zb_desc_t *)d->desc, cb, arg);
        return;
    }
    bool light = zb_generic_light(d), multi_opt = d->options && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(d->options, "multiEp"));
    for (int i = 0; d->ep && i < d->n_ep; i++)
    {
        const zb_endpoint_t *e = &d->ep[i];
        for (int j = 0; e->in && j < e->n_in; j++)
        {
            uint16_t c = e->in[j];
            bool dup = false;
            for (int k = 0; k < j; k++) if (e->in[k] == c) dup = true;
            const zb_generic_t *g = dup ? NULL : zb_generic_find(d, c);
            if (!g || !g->exposes)
                continue;
            int eps = 0; // the state suffix rule (zb_handlers_rx): cluster on several endpoints as in- or out-cluster
            for (int r = 0; r < d->n_ep; r++) if (ep_has(&d->ep[r], c)) eps++;
            for (const char *const *n = g->exposes; *n; n++)
            {
                zb_expose_t x;
                memset(&x, 0, sizeof(x));
                x.name = c == 0x0006 && light ? "light" : *n;
                x.ep = e->ep;
                x.multi = eps > 1 || multi_opt;
                zb_fmt_key(x.key, sizeof(x.key), x.name, x.ep, x.multi);
                const gmeta_t *m = gmeta(x.name);
                x.type = m ? m->type : x.name; // special: type = name
                x.unit = m ? m->unit : NULL;
                x.cls = m ? m->cls : NULL;
                x.state = m ? m->state : NULL;
                x.access = !strcmp(x.type, "sensor") || !strcmp(x.type, "binary") ? "r" : "rw";
                cb(d, &x, arg);
            }
        }
    }
}

static void json_cb(const zb_device_t *d, const zb_expose_t *x, void *arg)
{
    (void)d;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "name", x->name);
    cJSON_AddNumberToObject(o, "ep", x->ep);
    cJSON_AddStringToObject(o, "key", x->key);
    if (x->type) cJSON_AddStringToObject(o, "type", x->type);
    if (x->unit) cJSON_AddStringToObject(o, "unit", x->unit);
    if (x->cls) cJSON_AddStringToObject(o, "class", x->cls);
    if (x->access) cJSON_AddStringToObject(o, "access", x->access);
    cJSON_AddItemToArray((cJSON *)arg, o);
}

cJSON *zb_expose_json(const zb_device_t *d)
{
    cJSON *a = cJSON_CreateArray();
    zb_expose_list(d, json_cb, a);
    return a;
}

// ---------------------------------------------------------------- config builder
typedef enum { K_SENSOR, K_BINARY, K_SWITCH, K_SELECT, K_NUMBER, K_BUTTON, K_EVENT, K_LIGHT, K_COVER, K_CLIMATE } kind_t;
typedef struct { kind_t k; char obj[48]; } part_t;

static bool ev_key(const char *k) { return !strncmp(k, "action", 6) || !strncmp(k, "event", 5) || !strncmp(k, "scene", 5); }

// state key of a sub-property ("status", "level", ...) of expose x; the device state has the last word
static void sub_key(const zb_device_t *d, const zb_expose_t *x, const char *base, char out[48])
{
    if (!strcmp(base, x->name))
        snprintf(out, 48, "%s", x->key);
    else if (x->multi)
        snprintf(out, 48, "%s_%u", base, (unsigned)x->ep);
    else
        snprintf(out, 48, "%s", base);
    if (!d->state)
        return;
    char alt[48];
    size_t n = strlen(out);
    if (x->multi && n > 3 && out[n - 2] == '_' && out[n - 1] >= '0' && out[n - 1] <= '9')
        snprintf(alt, sizeof(alt), "%.*s", (int)(n - 2), out);
    else
        snprintf(alt, sizeof(alt), "%s_%u", out, (unsigned)x->ep);
    if (!cJSON_GetObjectItemCaseSensitive(d->state, out) && cJSON_GetObjectItemCaseSensitive(d->state, alt))
        snprintf(out, 48, "%s", alt);
}

// is the handler of state key base present for this endpoint (description: prop/act lists, generic: cluster)?
static bool has_key(const zb_device_t *d, const zb_expose_t *x, const char *base)
{
    const zb_desc_t *ds = (const zb_desc_t *)d->desc;
    if (!ds)
    {
        static const struct { const char *n; uint16_t c; } t[] = {
            { "status", 0x0006 }, { "level", 0x0008 }, { "colorTemperature", 0x0300 }, { "cover", 0x0104 },
            { "position", 0x0104 }, { "coverStatus", 0x0104 }, { "thermostat", 0x0201 } };
        for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++)
            if (!strcmp(t[i].n, base))
                for (int k = 0; k < d->n_ep; k++)
                    if (d->ep[k].ep == x->ep && ep_has(&d->ep[k], t[i].c))
                        return true;
        return false;
    }
    for (uint16_t i = 0; i < ds->n_prop + ds->n_act; i++)
    {
        const zb_lib_ref_t *r = i < ds->n_prop ? &ds->prop[i] : &ds->act[i - ds->n_prop];
        if ((!r->ep || r->ep == x->ep) && !strcmp(r->name, base))
            return true;
    }
    return false;
}

static cJSON *enum_list(const cJSON *opt)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(opt, "enum"), *it;
    cJSON *a = cJSON_CreateArray();
    if (cJSON_IsArray(v)) // labels as the device reports them
    {
        cJSON_ArrayForEach(it, v)
        {
            if (cJSON_IsString(it)) cJSON_AddItemToArray(a, cJSON_Duplicate(it, true));
            else if (cJSON_IsNumber(it)) cJSON_AddItemToArray(a, cJSON_CreateNumber(it->valuedouble));
        }
    }
    if (cJSON_IsObject(v)) // { "<raw value>": "<label>" }
    {
        const cJSON *val;
        cJSON_ArrayForEach(val, v)
        {
            if (cJSON_IsString(val)) cJSON_AddItemToArray(a, cJSON_CreateString(val->valuestring));
            else if (cJSON_IsNumber(val)) cJSON_AddItemToArray(a, cJSON_CreateNumber(val->valuedouble));
        }
    }
    return a;
}

static int plan(const zb_device_t *d, const zb_expose_t *x, part_t *p)
{
    const char *t = x->type;
    if (!t)
        return 0;
    if (!strcmp(t, "sensor"))
    {
        cJSON *e = x->opt ? enum_list(x->opt) : NULL;
        bool ev = ev_key(x->key) && e && cJSON_GetArraySize(e) > 0;
        cJSON_Delete(e);
        p[0].k = ev ? K_EVENT : K_SENSOR;
        snprintf(p[0].obj, sizeof(p[0].obj), "%s", x->key);
        return 1;
    }
    if (!strcmp(t, "binary") || !strcmp(t, "toggle"))
    {
        bool ro = !strcmp(t, "binary") || !x->access || !strcmp(x->access, "r");
        if (ro && (!x->access || !strcmp(x->access, "w")))
            return 0;
        p[0].k = ro ? K_BINARY : K_SWITCH;
        snprintf(p[0].obj, sizeof(p[0].obj), "%s", x->key);
        return 1;
    }
    if (!strcmp(t, "switch") || !strcmp(t, "light"))
    {
        if (!has_key(d, x, "status"))
            return 0;
        p[0].k = !strcmp(t, "switch") ? K_SWITCH : K_LIGHT;
        if (p[0].k == K_SWITCH)
            sub_key(d, x, "status", p[0].obj); // the entity is the state key, not the expose name
        else
            snprintf(p[0].obj, sizeof(p[0].obj), "%s", x->key);
        return 1;
    }
    if (!strcmp(t, "select"))
    {
        if (!x->opt || !cJSON_HasObjectItem(x->opt, "enum"))
            return 0;
        p[0].k = K_SELECT;
    }
    else if (!strcmp(t, "number"))
        p[0].k = K_NUMBER;
    else if (!strcmp(t, "button"))
        p[0].k = K_BUTTON;
    else if (!strcmp(t, "cover"))
    {
        if (!has_key(d, x, "cover") && !has_key(d, x, "position"))
            return 0;
        p[0].k = K_COVER;
    }
    else if (!strcmp(t, "thermostat"))
    {
        if (!has_key(d, x, "thermostat"))
            return 0;
        p[0].k = K_CLIMATE;
    }
    else
        return 0;
    snprintf(p[0].obj, sizeof(p[0].obj), "%s", x->key);
    return 1;
}

int zb_ha_count(const zb_device_t *d, const zb_expose_t *x)
{
    part_t p[2];
    return plan(d, x, p);
}

static const char *comp_of(kind_t k, const zb_device_t *d, const zb_expose_t *x)
{
    if (k == K_SENSOR) return "sensor";
    if (k == K_BINARY) return "binary_sensor";
    if (k == K_SWITCH) return "switch";
    if (k == K_SELECT) return "select";
    if (k == K_NUMBER) return "number";
    if (k == K_BUTTON) return "button";
    if (k == K_EVENT) return "event";
    if (k == K_LIGHT) return "light";
    if (k == K_COVER) return "cover";
    return "climate";
}

static char *state_topic(const zb_ha_ctx_t *c, const zb_device_t *d, char out[128])
{
    char id[ZB_GROUP_ID_STR_MAX];
    zb_group_id_str(d->ieee, id); // group_<id> for a group
    snprintf(out, 128, "%s/zigbee/%s/state", c->base, id);
    return out;
}
static char *set_topic(const zb_ha_ctx_t *c, const zb_device_t *d, const char *key, char out[128])
{
    char id[ZB_GROUP_ID_STR_MAX];
    zb_group_id_str(d->ieee, id); // group_<id> for a group
    snprintf(out, 128, "%s/zigbee/%s/set/%s", c->base, id, key);
    return out;
}

// <base>/zigbee/<ieee>/set (JSON commands)
static char *json_set_topic(const zb_ha_ctx_t *c, const zb_device_t *d, char out[128])
{
    char id[ZB_GROUP_ID_STR_MAX];
    zb_group_id_str(d->ieee, id); // group_<id> for a group
    snprintf(out, 128, "%s/zigbee/%s/set", c->base, id);
    return out;
}
static void tpl2(cJSON *o, const char *field, const char *key) // fan -> fan_only, other modes as the device reports them
{
    char buf[192];
    snprintf(buf, sizeof(buf), "{{ 'fan_only' if value_json.%s == 'fan' else value_json.%s }}", key, key);
    cJSON_AddStringToObject(o, field, buf);
}

// fields shared by every entity: identity, availability (gateway + device), device block
static cJSON *begin(const zb_ha_ctx_t *c, const zb_device_t *d, const zb_expose_t *x, const char *obj, const char *name)
{
    char id[ZB_GROUP_ID_STR_MAX], t[128], u[96], pn[112];
    zb_group_id_str(d->ieee, id); // group_<id> for a group
    const zb_desc_t *ds = (const zb_desc_t *)d->desc;
    const char *dn = d->name[0] ? d->name : d->model[0] ? d->model : id;
    cJSON *o = cJSON_CreateObject();
    if (!o)
        return NULL;
    cJSON_AddStringToObject(o, "name", name);
    (void)pn;
    snprintf(u, sizeof(u), "zb_%s_%s", id, obj);
    cJSON_AddStringToObject(o, "uniq_id", u);
    cJSON *av = cJSON_AddArrayToObject(o, "avty");
    snprintf(t, sizeof(t), "%s/status", c->base);
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "t", t);
    cJSON_AddItemToArray(av, a);
    snprintf(t, sizeof(t), "%s/zigbee/%s/avail", c->base, id);
    a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "t", t);
    cJSON_AddItemToArray(av, a);
    cJSON_AddStringToObject(o, "avty_mode", "all");
    cJSON *dev = cJSON_AddObjectToObject(o, "dev");
    cJSON *ids = cJSON_AddArrayToObject(dev, "ids");
    snprintf(u, sizeof(u), "zb_%s", id);
    cJSON_AddItemToArray(ids, cJSON_CreateString(u));
    cJSON_AddStringToObject(dev, "name", dn);
    cJSON_AddStringToObject(dev, "mf", d->manuf[0] ? d->manuf : ds && ds->vendor[0] ? ds->vendor : "");
    cJSON_AddStringToObject(dev, "mdl", d->model);
    if (d->fw[0])
        cJSON_AddStringToObject(dev, "sw", d->fw);
    if (c->device_id && c->device_id[0])
        cJSON_AddStringToObject(dev, "via_device", c->device_id);
    const cJSON *ic = x->opt ? cJSON_GetObjectItemCaseSensitive(x->opt, "icon") : NULL;
    if (cJSON_IsString(ic))
        cJSON_AddStringToObject(o, "ic", ic->valuestring);
    return o;
}

static void tpl(cJSON *o, const char *field, const char *fmt, const char *key)
{
    char buf[128];
    snprintf(buf, sizeof(buf), fmt, key);
    cJSON_AddStringToObject(o, field, buf);
}
#define T_VALUE "{{ value_json.%s }}"
#define T_ONOFF "{{ 'on' if value_json.%s in [true, 'on', 1] else 'off' }}"
#define T_BIN "{{ 'ON' if value_json.%s in [true, 'on', 1] else 'OFF' }}"

// unit as HA spells it
static const char *ha_unit(const char *u) { return !u ? NULL : !strcmp(u, "sec") ? "s" : u; }

static bool unit_ok(const char *units, const char *u)
{
    char pat[48], list[128];
    if (!u || strlen(u) > 24)
        return false;
    snprintf(pat, sizeof(pat), ";%s;", u);
    snprintf(list, sizeof(list), ";%s;", units);
    return strstr(list, pat) != NULL;
}

// homed class -> HA device class, allowed units, state class when the description has none
static const struct { const char *cls, *units, *sc; } s_cls[] = {
    { "battery", "%;V;", "measurement" }, { "carbon_dioxide", "ppm;", "measurement" }, { "co2", "ppm;", "measurement" },
    { "current", "A;mA;", "measurement" }, { "distance", "m;cm;km;in;ft;mi;mm;yd;", "measurement" },
    { "energy", "kWh;MWh;Wh;GJ;MJ;", "total_increasing" }, { "frequency", "Hz;kHz;MHz;GHz;", "measurement" },
    { "humidity", "%;", "measurement" }, { "illuminance", "lx;", "measurement" }, { "moisture", "%;", "measurement" },
    { "pm1", "µg/m³;", "measurement" }, { "pm25", "µg/m³;", "measurement" }, { "pm10", "µg/m³;", "measurement" },
    { "power", "W;kW;MW;GW;", "measurement" }, { "power_factor", "%;", "measurement" }, { "pressure", "Pa;hPa;kPa;mmHg;inHg;cbar;bar;psi;", "measurement" },
    { "temperature", "°C;°F;K;", "measurement" }, { "voltage", "V;mV;kV;", "measurement" },
    { "volatile_organic_compounds", "ppb;µg/m³;", "measurement" }, { "volatile_organic_compounds_parts", "ppb;ppm;", "measurement" },
};
static const char s_bcls[] = ";battery;battery_charging;carbon_monoxide;cold;connectivity;door;gas;heat;light;lock;moisture;motion;moving;"
                             "occupancy;opening;plug;power;presence;problem;running;safety;smoke;sound;tamper;update;vibration;window;";

static void add_class(cJSON *o, const zb_expose_t *x)
{
    if (!x->cls || !x->unit || !x->cls[0])
        return;
    for (size_t i = 0; i < sizeof(s_cls) / sizeof(s_cls[0]); i++)
        if (!strcmp(s_cls[i].cls, x->cls))
        {
            if (unit_ok(s_cls[i].units, x->unit))
                cJSON_AddStringToObject(o, "dev_cla", s_cls[i].cls);
            cJSON_AddStringToObject(o, "stat_cla", x->state && strcmp(x->state, "increasing") ? x->state : s_cls[i].sc);
            return;
        }
    if (x->state && (!strcmp(x->state, "measurement") || !strcmp(x->state, "total") || !strcmp(x->state, "increasing")))
        cJSON_AddStringToObject(o, "stat_cla", !strcmp(x->state, "increasing") ? "total_increasing" : x->state);
}

static cJSON *emit(const zb_ha_ctx_t *c, const zb_device_t *d, const zb_expose_t *x, const part_t *p)
{
    char st[128], sk[48], sk2[128];
    kind_t k = p->k;
    const char *key = p->obj;
    state_topic(c, d, st);
    cJSON *o = begin(c, d, x, key, x->key);
    if (!o)
        return NULL;
    if (k == K_SENSOR)
    {
        cJSON_AddStringToObject(o, "stat_t", st);
        tpl(o, "val_tpl", T_VALUE, key);
        const char *u = ha_unit(x->unit);
        if (u)
            cJSON_AddStringToObject(o, "unit_of_meas", u);
        add_class(o, x);
    }
    else if (k == K_BINARY)
    {
        cJSON_AddStringToObject(o, "stat_t", st);
        tpl(o, "val_tpl", T_BIN, key);
        const char *cls = x->cls && !strcmp(x->cls, "contact") ? "opening" : x->cls && !strcmp(x->cls, "waterLeak") ? "moisture" : x->cls;
        if (cls && unit_ok(s_bcls, cls))
            cJSON_AddStringToObject(o, "dev_cla", cls);
    }
    else if (k == K_SWITCH)
    {
        sub_key(d, x, !strcmp(x->type, "switch") ? "status" : x->key, sk);
        cJSON_AddStringToObject(o, "stat_t", st);
        tpl(o, "val_tpl", T_ONOFF, sk);
        cJSON_AddStringToObject(o, "cmd_t", set_topic(c, d, sk, sk2));
        cJSON_AddStringToObject(o, "pl_on", "on");
        cJSON_AddStringToObject(o, "pl_off", "off");
        if (!strcmp(x->type, "switch"))
        {
            // homed device option "switch": "outlet" = show it as an outlet in HA
            const cJSON *s = d->options ? cJSON_GetObjectItemCaseSensitive(d->options, x->key) : NULL;
            if (cJSON_IsString(s) && !strcmp(s->valuestring, "outlet"))
                cJSON_AddStringToObject(o, "dev_cla", "outlet");
        }
    }
    else if (k == K_SELECT)
    {
        cJSON *opts = enum_list(x->opt);
        if (x->access && !strcmp(x->access, "w"))
        {
            cJSON_AddStringToObject(o, "cmd_t", set_topic(c, d, key, sk2));
        }
        else
        {
            cJSON_AddStringToObject(o, "stat_t", st);
            tpl(o, "val_tpl", T_VALUE, key);
            cJSON_AddStringToObject(o, "cmd_t", set_topic(c, d, key, sk2));
        }
        cJSON_AddItemToObject(o, "ops", opts);
    }
    else if (k == K_NUMBER)
    {
        if (!(x->access && !strcmp(x->access, "w")))
        {
            cJSON_AddStringToObject(o, "stat_t", st);
            tpl(o, "val_tpl", T_VALUE, key);
        }
        cJSON_AddStringToObject(o, "cmd_t", set_topic(c, d, key, sk2));
        if (x->min || x->max)
        {
            double mn = x->min, mx = x->max <= x->min ? x->min + 1 : x->max; // HA needs max > min
            cJSON_AddNumberToObject(o, "min", mn);
            cJSON_AddNumberToObject(o, "max", mx);
        }
        if (x->step > 0)
        {
            cJSON_AddNumberToObject(o, "step", x->step);
            cJSON_AddStringToObject(o, "mode", x->step < 1 ? "box" : "slider");
        }
        else
            cJSON_AddStringToObject(o, "mode", "box");
        const char *u = ha_unit(x->unit);
        if (u)
            cJSON_AddStringToObject(o, "unit_of_meas", u);
    }
    else if (k == K_BUTTON)
    {
        cJSON_AddStringToObject(o, "press_t", set_topic(c, d, key, sk2));
        cJSON_AddStringToObject(o, "pl_prs", "true");
    }
    else if (k == K_EVENT)
    {
        cJSON_AddStringToObject(o, "stat_t", st);
        tpl(o, "val_tpl", T_VALUE, key);
        cJSON_AddStringToObject(o, "dev_cla", "button");
        cJSON *opts = enum_list(x->opt);
        if (!cJSON_GetArraySize(opts))
            cJSON_AddItemToArray(opts, cJSON_CreateString("press"));
        cJSON_AddItemToObject(o, "event_types", opts);
    }
    else if (k == K_LIGHT)
    {
        sub_key(d, x, "status", sk);
        cJSON_AddStringToObject(o, "stat_t", st);
        snprintf(sk2, sizeof(sk2), "{{ 'on' if value_json.%s == 'on' else 'off' }}", sk);
        cJSON_AddStringToObject(o, "val_tpl", sk2);
        cJSON_AddStringToObject(o, "cmd_t", set_topic(c, d, sk, sk2));
        cJSON_AddStringToObject(o, "pl_on", "on");
        cJSON_AddStringToObject(o, "pl_off", "off");
        cJSON *modes = cJSON_AddArrayToObject(o, "sup_clrm");
        cJSON_AddItemToArray(modes, cJSON_CreateString("onoff"));
        if (has_key(d, x, "level"))
        {
            sub_key(d, x, "level", sk);
            cJSON_AddStringToObject(o, "bri_t", st);
            tpl(o, "bri_tpl", T_VALUE, sk);
            cJSON_AddNumberToObject(o, "bri_scale", 254);
            cJSON_AddStringToObject(o, "bri_cmd_t", set_topic(c, d, sk, sk2));
            cJSON_AddItemToArray(modes, cJSON_CreateString("brightness"));
        }
        if (has_key(d, x, "colorTemperature"))
        {
            sub_key(d, x, "colorTemperature", sk);
            cJSON_AddStringToObject(o, "clr_temp_t", st);
            tpl(o, "clr_temp_tpl", T_VALUE, sk);
            cJSON_AddStringToObject(o, "clr_temp_cmd_t", set_topic(c, d, sk, sk2));
            cJSON_AddNumberToObject(o, "min_mirs", 153);
            cJSON_AddNumberToObject(o, "max_mirs", 500);
            cJSON_AddItemToArray(modes, cJSON_CreateString("color_temp"));
        }
    }
    else if (k == K_COVER)
    {
        bool state = has_key(d, x, "cover"), pos = has_key(d, x, "position");
        if (state)
        {
            sub_key(d, x, "cover", sk);
            cJSON_AddStringToObject(o, "stat_t", st);
            tpl(o, "val_tpl", T_VALUE, sk);
            cJSON_AddStringToObject(o, "val_open", "open");
            cJSON_AddStringToObject(o, "val_close", "closed");
            cJSON_AddStringToObject(o, "cmd_t", set_topic(c, d, "cover", sk2));
            cJSON_AddStringToObject(o, "pl_open", "open");
            cJSON_AddStringToObject(o, "pl_close", "close");
            cJSON_AddStringToObject(o, "pl_stop", "stop");
        }
        if (pos)
        {
            sub_key(d, x, "position", sk);
            cJSON_AddStringToObject(o, "pos_t", st);
            tpl(o, "pos_tpl", T_VALUE, sk);
            cJSON_AddNumberToObject(o, "pos_open", 100);
            cJSON_AddNumberToObject(o, "pos_closed", 0);
            cJSON_AddStringToObject(o, "pos_cmd_t", set_topic(c, d, sk, sk2));
        }
    }
    else // K_CLIMATE
    {
        sub_key(d, x, "temperature", sk);
        cJSON_AddStringToObject(o, "temp_stat_t", st);
        tpl(o, "temp_tpl", T_VALUE, sk);
        sub_key(d, x, "targetTemperature", sk);
        cJSON_AddStringToObject(o, "temp_cmd_t", set_topic(c, d, sk, sk2));
        sub_key(d, x, "systemMode", sk);
        cJSON_AddStringToObject(o, "mode_stat_t", st);
        tpl2(o, "mode_stat_tpl", sk);
        cJSON_AddStringToObject(o, "mode_cmd_t", json_set_topic(c, d, sk2));
        // HA says fan_only, the devices say fan
        cJSON_AddStringToObject(o, "mode_cmd_tpl", "{{ {'systemMode': 'fan' if value == 'fan_only' else value} | tojson }}");
        cJSON *modes = cJSON_AddArrayToObject(o, "modes");
        const char *m[] = {"off", "heat", "cool", "auto", "fan_only", "dry"};
        for (size_t i = 0; i < sizeof(m) / sizeof(m[0]); i++) cJSON_AddItemToArray(modes, cJSON_CreateString(m[i]));
        cJSON_AddNumberToObject(o, "min_temp", 7);
        cJSON_AddNumberToObject(o, "max_temp", 35);
        cJSON_AddNumberToObject(o, "temp_step", 0.5);
    }
    if (x->opt && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(x->opt, "diagnostic")))
        cJSON_AddStringToObject(o, "ent_cat", "diagnostic");
    return o;
}

// component + object id of config #idx of one expose (false past the end)
static bool part_of(const zb_device_t *d, const zb_expose_t *x, int idx, char comp[16], char obj[48])
{
    part_t p[2];
    if (idx < 0 || idx >= plan(d, x, p))
        return false;
    snprintf(comp, 16, "%s", comp_of(p[idx].k, d, x));
    strlcpy(obj, p[idx].obj, 48);
    return true;
}

char *zb_ha_build(const zb_ha_ctx_t *c, const zb_device_t *d, const zb_expose_t *x, int idx, char comp[16], char obj[48])
{
    part_t p[2];
    int n = plan(d, x, p);
    if (idx < 0 || idx >= n)
        return NULL;
    snprintf(comp, 16, "%s", comp_of(p[idx].k, d, x));
    strlcpy(obj, p[idx].obj, 48);
    cJSON *o = emit(c, d, x, &p[idx]);
    if (!o)
        return NULL;
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    return s;
}

// ---------------------------------------------------------------- publisher
// Called from the core task after (re)connect / when discovery is switched on: zb_disc_publish() for every
// device (the glue owns the device list). Weak default: nothing.
__attribute__((weak)) void zb_disc_resend_hook(void) {}

// Per device: the set of configs (component/object pairs) that should be on the broker, the topics
// still to clear, and cursors. zb_disc_tick() takes one item every 200 ms = ZB_DISC_RATE per second.
typedef struct {
    uint64_t ieee;
    const zb_device_t *d;
    uint32_t hash;
    char prefix[24];
    char *set, *clr; // "comp\0obj\0..." / "topic\0...", ended by an empty string
    int ns, nc, si, ci;
    bool done;
} rec_t;
static rec_t *s_recs;
static int s_nrecs;
static const zb_disc_io_t *s_io;
static zb_disc_stats_t s_st;
static bool s_reload;   // (re)connect: announce every device again
static int s_div, s_backoff, s_watch;
static bool s_was_on = true;

void zb_disc_set_io(const zb_disc_io_t *io) { s_io = io; }
void zb_disc_stats(zb_disc_stats_t *out) { *out = s_st; }
void zb_disc_on_connect(void) { s_reload = true; }

static bool enabled(void) { return s_io && s_io->enabled ? s_io->enabled() : false; }

static int pack_count(const char *p)
{
    int n = 0;
    if (!p)
        return 0;
    while (*p)
    {
        p += strlen(p) + 1;
        n++;
    }
    return n / 2;
}
// part 0|1 (component, object id) of the i-th entry of a "comp\0obj\0..." list
static const char *pack_at(const char *p, int i, int sub)
{
    int n = 0;
    while (p && *p)
    {
        if (n == 2 * i + sub)
            return p;
        p += strlen(p) + 1;
        n++;
    }
    return "";
}
// i-th string of a "topic\0..." list
static const char *pack_str(const char *p, int i)
{
    while (p && *p && i > 0)
    {
        p += strlen(p) + 1;
        i--;
    }
    return p && *p ? p : "";
}

static rec_t *rec_find(uint64_t ieee, bool create)
{
    rec_t *fr = NULL;
    for (int i = 0; i < s_nrecs; i++)
    {
        if (s_recs[i].d && s_recs[i].ieee == ieee)
            return &s_recs[i];
        if (!s_recs[i].d && !fr)
            fr = &s_recs[i];
    }
    if (!create)
        return NULL;
    if (!fr)
    {
        int n = s_nrecs ? s_nrecs * 2 : 16;
        rec_t *nr = realloc(s_recs, (size_t)n * sizeof(rec_t));
        if (!nr)
            return NULL;
        memset(nr + s_nrecs, 0, (size_t)(n - s_nrecs) * sizeof(rec_t));
        fr = nr + s_nrecs;
        s_recs = nr;
        s_nrecs = n;
    }
    memset(fr, 0, sizeof(*fr));
    fr->ieee = ieee;
    fr->d = (const zb_device_t *)(uintptr_t)1; // occupied while being filled
    return fr;
}

static uint32_t fnv(uint32_t h, const char *s)
{
    while (s && *s)
    {
        h ^= (uint8_t)*s++;
        h *= 16777619u;
    }
    return h ^ 0x9eu;
}
static uint32_t fnv_f(uint32_t h, double f)
{
    union { double d; uint32_t u[2]; } u = {f};
    return ((h ^ u.u[0]) * 16777619u ^ u.u[1]) * 16777619u;
}

typedef struct { uint32_t h; int n; } hash_ctx_t;
static void hash_cb(const zb_device_t *d, const zb_expose_t *x, void *arg)
{
    hash_ctx_t *c = arg;
    c->h = fnv(c->h, x->name);
    c->h = fnv(c->h, x->key);
    c->h = fnv(c->h, x->type);
    c->h = fnv(c->h, x->unit);
    c->h = fnv(c->h, x->cls);
    c->h = fnv(c->h, x->access);
    c->h = fnv(c->h, x->state);
    c->h = fnv_f(c->h, x->min);
    c->h = fnv_f(c->h, x->max);
    c->h = fnv_f(c->h, x->step);
    c->n += zb_ha_count(d, x);
}

typedef struct { char *set; int len, cap, n; } set_ctx_t;
static void set_cb(const zb_device_t *d, const zb_expose_t *x, void *arg)
{
    set_ctx_t *c = arg;
    for (int i = 0; ; i++)
    {
        char comp[16], obj[48];
        if (!part_of(d, x, i, comp, obj))
            break;
        int need = (int)strlen(comp) + (int)strlen(obj) + 2;
        if (c->len + need + 1 > c->cap)
            continue;
        memcpy(c->set + c->len, comp, strlen(comp) + 1);
        c->len += (int)strlen(comp) + 1;
        memcpy(c->set + c->len, obj, strlen(obj) + 1);
        c->len += (int)strlen(obj) + 1;
        c->n++;
    }
}

// topics of the current set -> clear list (remove, prefix change, discovery off)
static void queue_clear(rec_t *r)
{
    char rid[ZB_GROUP_ID_STR_MAX];
    zb_group_id_str(r->ieee, rid);
    int n = pack_count(r->set), len = 2;
    for (int i = 0; i < n; i++)
        len += (int)strlen(r->prefix) + (int)strlen(pack_at(r->set, i, 0)) + (int)strlen(pack_at(r->set, i, 1)) + 32; // "/"+16+"/"+"/config" + NUL
    char *c = len > 2 ? malloc((size_t)len) : NULL;
    if (c)
    {
        int o = 0;
        for (int i = 0; i < n; i++)
            o += 1 + snprintf(c + o, (size_t)(len - o), "%s/%s/%s/%s/config", r->prefix, pack_at(r->set, i, 0), rid, pack_at(r->set, i, 1));
        c[o] = 0;
    }
    free(r->clr);
    r->clr = c;
    r->nc = c ? n : 0;
    r->ci = 0;
}

static void drop_set(rec_t *r)
{
    free(r->set);
    r->set = NULL;
    r->ns = r->si = 0;
    r->hash = 0;
    r->done = false;
}

static int pub(const char *topic, const char *data)
{
    return s_io->pub ? s_io->pub(topic, data, (int)strlen(data), 0, 1) : -1;
}

void zb_disc_publish(const zb_device_t *d)
{
    if (!d || d->logical_type == 0)
        return; // coordinator
    bool on = enabled();
    rec_t *r = rec_find(d->ieee, true);
    if (!r)
        return;
    if (!on && !r->set)
        return;
    if (d->lib_state == ZB_LIB_PENDING)
        return; // description still being fetched: do not announce generic entities first
    hash_ctx_t hc = {2166136261u, 0};
    zb_expose_list(d, hash_cb, &hc);
    hc.h = fnv(hc.h, d->name);
    hc.h = fnv(hc.h, d->manuf);
    hc.h = fnv(hc.h, d->model);
    hc.h = fnv(hc.h, d->fw);
    hc.h = fnv(hc.h, d->removed ? "removed" : "");
    char prefix[24];
    snprintf(prefix, sizeof(prefix), "%s", on && s_io->ha_prefix ? s_io->ha_prefix() : "");
    if (on && r->set && r->hash == hc.h && r->si >= r->ns && !strcmp(prefix, r->prefix))
        return; // unchanged and on the broker
    if (!on || d->removed || hc.n == 0 || strcmp(prefix, r->prefix))
    {
        queue_clear(r);
        drop_set(r);
    }
    r->d = d;
    r->ieee = d->ieee;
    r->hash = hc.h;
    snprintf(r->prefix, sizeof(r->prefix), "%s", prefix);
    if (!on || d->removed)
        return;
    if (!hc.n)
    {
        r->done = true;
        return;
    }
    char *old = r->set;
    int old_n = pack_count(old);
    set_ctx_t c = {malloc((size_t)hc.n * 68 + 2), 0, hc.n * 68 + 2, 0};
    if (!c.set)
    {
        drop_set(r);
        return;
    }
    zb_expose_list(d, set_cb, &c);
    c.set[c.len] = 0; // end of the list (an empty string)
    if (old)
    {
        // entities that are gone (library change): clear their topics before the new ones
        char rid[ZB_GROUP_ID_STR_MAX];
        zb_group_id_str(r->ieee, rid);
        int ci = 0, nc = 0;
        char *clr = old_n ? malloc((size_t)old_n * 160 + 2) : NULL;
        if (clr)
        {
            for (int i = 0; i < old_n; i++)
            {
                bool kept = false;
                for (int j = 0; j < c.n && !kept; j++)
                    kept = !strcmp(pack_at(old, i, 0), pack_at(c.set, j, 0)) && !strcmp(pack_at(old, i, 1), pack_at(c.set, j, 1));
                if (kept)
                    continue; // same entity: the new config overwrites the retained one
                ci += 1 + snprintf(clr + ci, (size_t)(old_n * 160 + 2 - ci), "%s/%s/%s/%s/config", r->prefix, pack_at(old, i, 0), rid, pack_at(old, i, 1));
                nc++;
            }
            clr[ci] = 0;
            free(r->clr);
            r->clr = clr;
            r->nc = nc;
            r->ci = 0;
        }
    }
    free(old);
    r->set = c.set;
    r->ns = c.n;
    r->si = 0;
    r->done = false;
}

void zb_disc_remove(uint64_t ieee)
{
    rec_t *r = rec_find(ieee, false);
    if (!r)
        return;
    queue_clear(r);
    drop_set(r);
}

// config #idx over all exposes of a device
typedef struct { int want, idx; zb_expose_t x; bool ok; } find_t;
static void find_cb(const zb_device_t *d, const zb_expose_t *x, void *arg)
{
    find_t *c = arg;
    int n = zb_ha_count(d, x);
    if (!c->ok && c->want < n)
    {
        c->x = *x;
        c->idx = c->want;
        c->ok = true;
    }
    c->want -= n;
}

static int publish_one(rec_t *r, int idx)
{
    find_t f;
    memset(&f, 0, sizeof(f));
    f.want = idx;
    zb_expose_list(r->d, find_cb, &f);
    if (!f.ok)
        return 0;
    zb_ha_ctx_t c = {s_io->base ? s_io->base() : "xzg", r->prefix, s_io->device_id ? s_io->device_id() : ""};
    char comp[16], obj[48];
    char *j = zb_ha_build(&c, r->d, &f.x, f.idx, comp, obj);
    if (!j)
        return 0;
    char topic[176];
    char id[ZB_GROUP_ID_STR_MAX];
    zb_group_id_str(r->ieee, id);
    snprintf(topic, sizeof(topic), "%s/%s/%s/%s/config", r->prefix, comp, id, obj);
    int rc = pub(topic, j);
    free(j);
    if (rc >= 0)
        s_st.published++;
    return rc;
}

void zb_disc_tick(void)
{
    if (++s_watch >= 10) // once a second: live settings
    {
        s_watch = 0;
        bool on = enabled();
        if (on != s_was_on)
        {
            s_was_on = on;
            if (!on)
            {
                for (int i = 0; i < s_nrecs; i++)
                    if (s_recs[i].d && s_recs[i].set)
                    {
                        queue_clear(&s_recs[i]);
                        drop_set(&s_recs[i]);
                    }
            }
            else
                s_reload = true;
        }
        if (on && s_io->ha_prefix)
            for (int i = 0; i < s_nrecs; i++)
                if (s_recs[i].d && s_recs[i].set && strcmp(s_recs[i].prefix, s_io->ha_prefix()))
                    zb_disc_publish(s_recs[i].d); // clears the old prefix, announces under the new one
    }
    if (s_reload && enabled())
    {
        s_reload = false; // (re)connect: the broker may be new -> every config again, plus devices not yet announced
        for (int i = 0; i < s_nrecs; i++)
            if (s_recs[i].set)
            {
                s_recs[i].si = 0;
                s_recs[i].done = false;
            }
        zb_disc_resend_hook();
    }
    if (s_backoff > 0)
    {
        s_backoff--;
        return;
    }
    if (++s_div < 1000 / ZB_DISC_RATE / 100) // one item every 200 ms at 100 ms ticks
        return;
    s_div = 0;
    for (int i = 0; i < s_nrecs; i++)
    {
        rec_t *r = &s_recs[i];
        if (!r->d || r->done)
            continue;
        if (r->ci < r->nc)
        {
            if (pub(pack_str(r->clr, r->ci), "") < 0)
            {
                s_backoff = 10; // not connected: retry in a second
                return;
            }
            r->ci++;
            s_st.cleared++;
            return;
        }
        if (r->si < r->ns)
        {
            if (publish_one(r, r->si) < 0)
            {
                s_backoff = 10;
                return;
            }
            r->si++;
            return;
        }
        free(r->clr);
        r->clr = NULL;
        r->nc = r->ci = 0;
        r->done = true;
        if (r->ns == 0)
            r->d = NULL; // nothing announced: forget the record
    }
}

