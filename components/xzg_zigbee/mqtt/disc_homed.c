// HOMEd discovery for the local coordinator: retained device definitions for homed-custom >= 2.2.0.
// See disc_homed.h. IDF-free (host tests: tests/zigbee/test_disc_homed.c).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "disc_homed.h"
#include "zb_handlers.h" // in include/: used by zb_mqtt.c and main/zigbee_glue.c
#include "zb_lib.h"

// zb core API (zb_core.h): used from the zb core task only (zb_mqtt_tick <- zb_glue_tick, D6)
extern int zb_dev_count(void);
extern zb_device_t *zb_dev_at(int i);

static char s_prefix[ZB_HOMED_PREFIX_MAX + 1] = "homed";
static const zb_mqtt_io_t *s_io;
static const char *base(void) { return s_io && s_io->base ? s_io->base() : "xzg"; }
void zb_disc_homed_id(uint64_t ieee, char id[24]) // "zb_<ieee>", or "zb_group_<id>" for a group
{
    char s[ZB_GROUP_ID_STR_MAX];
    snprintf(id, 24, "zb_%s", zb_group_id_str(ieee, s));
}
void zb_homed_id(uint64_t ieee, char id[24]) { zb_disc_homed_id(ieee, id); }
void zb_homed_topic(uint64_t ieee, char *topic, size_t n)
{
    char id[24];
    zb_disc_homed_id(ieee, id);
    snprintf(topic, n, "%s/custom/%s", s_prefix, id);
}

// ---- definition ----------------------------------------------------------------------------------------
// Special exposes of homed-common (ExposeObject::special()): one expose, several state keys.
typedef struct { const char *name, *rw, *ro; } special_t;
static const special_t SPECIAL[] = {
    {"switch", "status", ""}, {"lock", "status", ""},
    {"light", "status level color colorTemperature", ""},
    {"cover", "position", ""}, {"media", "status input volume mute pause", ""},
    {"thermostat", "targetTemperature systemMode operationMode fanMode swingMode heatMode", "temperature runningStatus"},
};

// Generic mode (no library description): exposes of the shared generic table (zb_generic_find = homed recognizeDevice).

#define KEY_MAX (ZB_LIB_NAME_MAX + 5)
typedef struct { cJSON *ex, *opt, *bind; char state[128], dev[128]; bool multi; const zb_device_t *d; } bctx_t;
typedef struct { char key[KEY_MAX], base[KEY_MAX]; } key_t; // key = as published in our state (maybe "_<ep>")

static const special_t *special_find(const char *name)
{
    for (size_t i = 0; i < sizeof(SPECIAL) / sizeof(SPECIAL[0]); i++)
        if (!strcmp(SPECIAL[i].name, name)) return &SPECIAL[i];
    return NULL;
}

// homed-common ExposeObject::special(): a "special" expose with its state keys (return = rw list, *ro = ro list);
// NULL when the name is not special. Used by the groups (core/groups.c) for the state of a group.
const char *zb_homed_special(const char *name, const char **ro)
{
    const special_t *sp = name ? special_find(name) : NULL;
    if (!sp)
        return NULL;
    *ro = sp->ro;
    return sp->rw;
}

static bool has_expose(const bctx_t *c, const char *key)
{
    for (const cJSON *it = c->ex->child; it; it = it->next)
        if (cJSON_IsString(it) && !strcmp(it->valuestring, key)) return true;
    return false;
}

static void set_key(cJSON *o, const char *key, cJSON *item) // replace or add (cJSON_Replace* does not add)
{
    cJSON_Delete(cJSON_DetachItemFromObjectCaseSensitive(o, key));
    cJSON_AddItemToObject(o, key, item);
}

static void add_expose(bctx_t *c, const char *key)
{
    if (!has_expose(c, key)) cJSON_AddItemToArray(c->ex, cJSON_CreateString(key));
}

// option object of an expose: by full key, then by the base name (before "_<ep>"), as homed-custom does
static const cJSON *opt_of(const bctx_t *c, const key_t *k)
{
    const cJSON *o = cJSON_GetObjectItemCaseSensitive(c->opt, k->key);
    if (cJSON_IsObject(o)) return o;
    o = cJSON_GetObjectItemCaseSensitive(c->opt, k->base);
    return cJSON_IsObject(o) ? o : NULL;
}

static bool opt_is(const cJSON *o, const char *name, const char *value)
{
    const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, name) : NULL;
    return cJSON_IsString(v) && !strcmp(v->valuestring, value);
}

// The device state has the last word: the state handlers suffix a key "_<ep>" when the cluster sits on several
// endpoints (as in- or out-cluster) or the device option multiEp is set. If the computed form is not in the state but
// the other form is, bind the one that is really published.
static void state_key(const zb_device_t *d, char *key, size_t n, uint8_t ep)
{
    if (!d || !d->state || cJSON_GetObjectItemCaseSensitive(d->state, key)) return;
    char alt[KEY_MAX], *us = strrchr(key, '_');
    if (us && us[1] && strspn(us + 1, "0123456789") == strlen(us + 1) && strtoul(us + 1, NULL, 10) == ep && us > key)
        snprintf(alt, sizeof(alt), "%.*s", (int)(us - key), key);
    else
        snprintf(alt, sizeof(alt), "%s_%u", key, (unsigned)ep);
    if (strcmp(alt, key) && cJSON_GetObjectItemCaseSensitive(d->state, alt)) snprintf(key, n, "%s", alt);
}

static bool ep_has(const zb_endpoint_t *e, uint16_t c)
{
    for (int j = 0; e->in && j < e->n_in; j++) if (e->in[j] == c) return true;
    for (int j = 0; e->out && j < e->n_out; j++) if (e->out[j] == c) return true;
    return false;
}

// binding of one state key: reads T/zigbee/<ieee>/state; "out" adds T/zigbee/<ieee>/set/<key> (raw value)
static void add_binding(bctx_t *c, const char *key, bool out, const char *out_pattern)
{
    if (cJSON_GetObjectItemCaseSensitive(c->bind, key)) return;
    cJSON *b = cJSON_AddObjectToObject(c->bind, key);
    char pat[64], topic[160];
    snprintf(pat, sizeof(pat), "{{ json.%s }}", key);
    cJSON_AddStringToObject(b, "inTopic", c->state);
    cJSON_AddStringToObject(b, "inPattern", pat);
    if (!out) return;
    snprintf(topic, sizeof(topic), "%s/set/%s", c->dev, key);
    cJSON_AddStringToObject(b, "outTopic", topic);
    cJSON_AddStringToObject(b, "outPattern", out_pattern ? out_pattern : "{{ value }}");
}

static bool writable(const bctx_t *c, const zb_desc_t *ds, uint8_t ep, const key_t *k)
{
    const cJSON *o = opt_of(c, k);
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(o, "type");
    bool ro_type = cJSON_IsString(t) && (!strcmp(t->valuestring, "sensor") || !strcmp(t->valuestring, "binary") || !strcmp(t->valuestring, "binary_sensor"));
    // an action of the description makes any expose writable, "access":"r" alone makes only that difference
    if (ds && zb_fmt_ref_find(ds->act, ds->n_act, ep, k->base)) return true;
    if (opt_is(o, "access", "r") || ro_type || !cJSON_IsString(t)) return false;
    return true;
}

static void add_one(bctx_t *c, const zb_desc_t *ds, const char *name, uint8_t ep)
{
    key_t k;
    snprintf(k.key, sizeof(k.key), "%s", name);
    snprintf(k.base, sizeof(k.base), "%s", name);
    char *us = strchr(k.base, '_'); // homed naming: the base name is before the first "_<ep>"
    if (us) *us = 0;
    zb_fmt_key(k.key, sizeof(k.key), name, ep, c->multi);
    state_key(c->d, k.key, sizeof(k.key), ep);
    add_expose(c, k.key);
    const special_t *sp = special_find(k.base);
    if (!sp)
    {
        add_binding(c, k.key, writable(c, ds, ep, &k), NULL);
        return;
    }
    bool ro = opt_is(opt_of(c, &k), "access", "r");
    for (int pass = 0; pass < 2; pass++)
        for (const char *p = pass ? sp->ro : sp->rw; p && *p;)
        {
            char prop[ZB_LIB_NAME_MAX + 2], pk[KEY_MAX];
            int n = 0;
            if (sscanf(p, "%31s%n", prop, &n) != 1) break;
            p += n;
            while (*p == ' ') p++;
            zb_fmt_key(pk, sizeof(pk), prop, ep, c->multi);
            state_key(c->d, pk, sizeof(pk), ep);
            add_binding(c, pk, !pass && !ro, !strcmp(prop, "color") ? "[{{ value[0] }}, {{ value[1] }}, {{ value[2] }}]" : NULL);
        }
}

cJSON *zb_homed_definition(const zb_device_t *d, const char *base)
{
    if (!d || !base) return NULL;
    const zb_desc_t *ds = d->desc;
    bctx_t c = {.multi = false, .d = d};
    char ieee[ZB_GROUP_ID_STR_MAX];
    zb_group_id_str(d->ieee, ieee); // group_<id> for a group
    snprintf(c.state, sizeof(c.state), "%s/zigbee/%s/state", base, ieee);
    snprintf(c.dev, sizeof(c.dev), "%s/zigbee/%s", base, ieee);

    cJSON *root = cJSON_CreateObject();
    c.ex = cJSON_AddArrayToObject(root, "exposes");
    c.opt = cJSON_AddObjectToObject(root, "options");
    c.bind = cJSON_AddObjectToObject(root, "bindings");
    // options: description first, device options win (zb_handlers::desc_opt convention)
    for (int pass = 0; pass < 2; pass++)
    {
        const cJSON *src = pass ? d->options : (const cJSON *)(ds ? ds->options : NULL);
        for (const cJSON *it = src ? src->child : NULL; it; it = it->next)
            if (it->string) set_key(c.opt, it->string, cJSON_Duplicate(it, true));
    }
    if (ds)
    {
        c.multi = zb_fmt_multi_ep(ds);
        for (uint16_t i = 0; i < ds->n_exp; i++) add_one(&c, ds, ds->exp[i].name, ds->exp[i].ep);
    }
    else
    {
        bool light = zb_generic_light(d);
        for (int k = 0; k < d->n_ep; k++)
            for (int j = 0; d->ep[k].in && j < d->ep[k].n_in; j++)
            {
                uint16_t cl = d->ep[k].in[j];
                const zb_generic_t *g = zb_generic_find(d, cl);
                if (!g || !g->exposes) continue;
                int n = 0; // endpoints with this cluster as in- or out-cluster (the suffix rule of the state handlers)
                for (int q = 0; q < d->n_ep; q++) n += ep_has(&d->ep[q], cl) != 0;
                c.multi = n > 1 || cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(d->options, "multiEp")); // -> keys "_<ep>"
                if (cl == 0x0006 && light && ep_has(&d->ep[k], 0x0008)) // homed options light_<ep>: ["level"]
                {
                    char ok[KEY_MAX];
                    snprintf(ok, sizeof(ok), c.multi ? "light_%u" : "light", (unsigned)d->ep[k].ep);
                    cJSON *l = cJSON_CreateArray();
                    cJSON_AddItemToArray(l, cJSON_CreateString("level"));
                    set_key(c.opt, ok, l);
                }
                for (const char *const *e = g->exposes; *e; e++)
                    add_one(&c, NULL, cl == 0x0006 && light ? "light" : *e, d->ep[k].ep);
            }
    }
    if (!has_expose(&c, "linkQuality")) add_expose(&c, "linkQuality"); // always in our state (§5)
    add_binding(&c, "linkQuality", false, NULL);
    char avail[160]; // c.dev (128) + "/avail"
    snprintf(avail, sizeof(avail), "%s/avail", c.dev);
    cJSON_AddStringToObject(root, "availabilityTopic", avail);
    cJSON_AddStringToObject(root, "name", d->name[0] ? d->name : ieee);
    const char *note = ds && ds->text[0] ? ds->text : d->model;
    cJSON_AddStringToObject(root, "note", note ? note : "");
    return root;
}

// ---- change detection + rate-limited publishing (zb core task) ------------------------------------------
typedef struct { uint64_t ieee; uint32_t sig, pub_sig; bool used, published, pending, seen; } slot_t;
static slot_t *s_slots;
static int s_nslots;
static bool s_enabled;
static uint32_t s_scan_ms, s_pub_ms, s_retry_ms;

static uint32_t fnv(const char *s, uint32_t h)
{
    if (!s) return h;
    while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h;
}
static uint32_t now(void) { return s_io && s_io->now_ms ? s_io->now_ms() : 0; }

// everything the definition depends on (cheap: no JSON is built for unchanged devices)
static uint32_t sig_of(const zb_device_t *d)
{
    const zb_desc_t *ds = d->desc;
    uint32_t h = fnv(d->manuf, fnv(d->model, fnv(d->name, 2166136261u)));
    for (const cJSON *it = d->state ? d->state->child : NULL; it; it = it->next) h = fnv(it->string, h); // key names only
    return h ^ d->lib_hash ^ ((uint32_t)d->lib_state << 8) ^ ((uint32_t)(uintptr_t)d->options << 16)
        ^ ((uint32_t)cJSON_GetArraySize(d->options) * 31u) ^ (ds ? ds->hash * 2654435761u ^ (uint32_t)(uintptr_t)ds->options : 0u);
}

static void clear(uint64_t ieee);
void zb_disc_homed_configure(bool enable, const char *prefix)
{
    char np[sizeof(s_prefix)];
    snprintf(np, sizeof(np), "%s", prefix && *prefix ? prefix : "homed");
    char *slash = strchr(np, '/'); // custom listens on "<prefix>/custom/#": the prefix is a single level
    if (slash) *slash = 0;
    bool moved = strcmp(np, s_prefix) != 0;
    // disabled or new prefix: drop every retained definition under the OLD prefix first
    if (s_enabled && (!enable || moved))
        for (int i = 0; i < s_nslots; i++)
            if (s_slots[i].used && s_slots[i].published) { clear(s_slots[i].ieee); s_slots[i].published = false; }
    memcpy(s_prefix, np, sizeof(s_prefix));
    s_enabled = enable;
    if (enable) { s_scan_ms = 0; s_retry_ms = 0; s_pub_ms = 0; }
}

// live settings (MQTT page: mqttCfg.homed / homedPrefix), polled in the core task like disc_ha's enabled()
static bool (*s_cfg_en)(void);
static const char *(*s_cfg_prefix)(void);
void zb_disc_homed_set_cfg(bool (*en)(void), const char *(*prefix)(void)) { s_cfg_en = en; s_cfg_prefix = prefix; }
static void poll_cfg(void)
{
    if (!s_cfg_en) return;
    bool en = s_cfg_en();
    const char *p = s_cfg_prefix ? s_cfg_prefix() : NULL;
    char np[sizeof(s_prefix)];
    snprintf(np, sizeof(np), "%s", p && *p ? p : "homed");
    char *slash = strchr(np, '/');
    if (slash) *slash = 0;
    if (en != s_enabled || strcmp(np, s_prefix)) zb_disc_homed_configure(en, np);
}

void zb_disc_homed_set_io(const zb_mqtt_io_t *io) { s_io = io; }

static void clear(uint64_t ieee)
{
    char topic[ZB_HOMED_TOPIC_MAX];
    zb_homed_topic(ieee, topic, sizeof(topic));
    if (s_io && s_io->pub) s_io->pub(topic, "", 0, 0, 1);
}

void zb_disc_homed_remove(uint64_t ieee)
{
    for (int i = 0; i < s_nslots; i++)
        if (s_slots[i].used && s_slots[i].ieee == ieee) { s_slots[i].used = false; break; }
    clear(ieee);
}

void zb_disc_homed_connected(void)
{
    s_scan_ms = 0; // rescan + re-send: the broker (or the HOMEd database) may be new
    for (int i = 0; i < s_nslots; i++)
        if (s_slots[i].used) s_slots[i].pub_sig = ~s_slots[i].sig;
}

static slot_t *slot(uint64_t ieee)
{
    slot_t *fr = NULL;
    for (int i = 0; i < s_nslots; i++)
    {
        if (s_slots[i].used && s_slots[i].ieee == ieee) return &s_slots[i];
        if (!s_slots[i].used && !fr) fr = &s_slots[i];
    }
    if (!fr)
    {
        int n = s_nslots ? s_nslots * 2 : 16;
        slot_t *ns = realloc(s_slots, (size_t)n * sizeof(slot_t));
        if (!ns) return NULL;
        memset(ns + s_nslots, 0, (size_t)(n - s_nslots) * sizeof(slot_t));
        fr = ns + s_nslots;
        s_slots = ns;
        s_nslots = n;
    }
    memset(fr, 0, sizeof(*fr));
    fr->used = true;
    fr->ieee = ieee;
    return fr;
}

// groups (core/groups.c) are published like devices; these fallbacks keep the module usable without groups.c
__attribute__((weak)) const zb_device_t *zb_group_dev(uint64_t ieee) { return NULL; }
__attribute__((weak)) int zb_group_count(void) { return 0; }
__attribute__((weak)) const zb_device_t *zb_group_at(int i) { return NULL; }
static const zb_device_t *dev_find(uint64_t ieee)
{
    for (int i = 0; i < zb_dev_count(); i++)
        if (zb_dev_at(i) && zb_dev_at(i)->ieee == ieee) return zb_dev_at(i);
    return zb_group_dev(ieee);
}

void zb_disc_homed_tick(void)
{
    poll_cfg();
    if (!s_enabled) return;
    uint32_t t = now();
    if (t - s_scan_ms >= 2000 || t < s_scan_ms) // device scan every 2 s
    {
        s_scan_ms = t;
        for (int i = 0; i < s_nslots; i++) s_slots[i].seen = false;
        int nd = zb_dev_count(), ng = zb_group_count();
        for (int i = 0; i < nd + ng; i++)
        {
            const zb_device_t *d = i < nd ? zb_dev_at(i) : zb_group_at(i - nd);
            // only interviewed devices; a pending library answer would change the exposes right after
            if (!d || d->removed || !d->logical_type || d->interview != ZB_IV_DONE || d->lib_state == ZB_LIB_PENDING) continue;
            slot_t *sl = slot(d->ieee);
            if (!sl) break;
            sl->seen = true;
            sl->sig = sig_of(d);
            sl->pending = !sl->published || sl->sig != sl->pub_sig;
        }
        for (int i = 0; i < s_nslots; i++)
            if (s_slots[i].used && !s_slots[i].seen)
            {
                if (s_slots[i].published) clear(s_slots[i].ieee); // gone from the device DB: drop the HOMEd device
                s_slots[i].used = false;
            }
    }
    if (t - s_pub_ms < ZB_HOMED_RATE_MS || (s_retry_ms && (int32_t)(t - s_retry_ms) < 0)) return;
    for (int i = 0; i < s_nslots; i++)
    {
        slot_t *sl = &s_slots[i];
        if (!sl->used || !sl->pending) continue;
        const zb_device_t *d = dev_find(sl->ieee);
        if (!d) { sl->used = false; continue; }
        cJSON *def = zb_homed_definition(d, base());
        char *js = def ? cJSON_PrintUnformatted(def) : NULL, topic[ZB_HOMED_TOPIC_MAX];
        cJSON_Delete(def);
        zb_homed_topic(sl->ieee, topic, sizeof(topic));
        if (!js || (s_io && s_io->pub && s_io->pub(topic, js, (int)strlen(js), 0, 1) >= 0))
        {
            sl->published = true;
            sl->pub_sig = sl->sig;
            sl->pending = false;
        }
        else s_retry_ms = t + 1000; // not connected: try again in a second
        free(js);
        s_pub_ms = t;
        return; // at most one definition per tick
    }
}
