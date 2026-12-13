// MQTT state/set/cmd/event/availability for the local coordinator (line D), docs/ZIGBEE_INTERFACES.md §5
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "zb_mqtt.h"
#include "zb_disc.h"
#include "disc_homed.h"

// Discovery hook: line E (disc_ha.c) / stage 6 (disc_homed.c) provide the real one.
__attribute__((weak)) void zb_disc_remove(uint64_t ieee) { (void)ieee; }
// HOMEd discovery (stage 6, disc_homed.c): weak so the host tests build without that file.
__attribute__((weak)) void zb_disc_homed_tick(void) {}
__attribute__((weak)) void zb_disc_homed_connected(void) {}
__attribute__((weak)) void zb_disc_homed_remove(uint64_t ieee) { (void)ieee; }

static const zb_mqtt_io_t *s_io;
static const zb_mqtt_core_t *s_core;
static zb_mqtt_stats_t s_st;

typedef struct { uint64_t ieee; uint32_t hash, last_ms; bool pending, used; } slot_t;
static slot_t *s_slots;
static int s_nslots;
static uint32_t s_bucket_ms; // token bucket: start of current 1 s window
static int s_bucket_n;

void zb_mqtt_set_io(const zb_mqtt_io_t *io) { s_io = io; }
void zb_mqtt_set_core(const zb_mqtt_core_t *c) { s_core = c; }
void zb_mqtt_stats(zb_mqtt_stats_t *out) { *out = s_st; }

void zb_mqtt_ieee_str(uint64_t ieee, char out[17]) { snprintf(out, 17, "%016llx", (unsigned long long)ieee); }
// "group_<id>" for a group device, else the 16 hex digits of the device address (topic part, SSE/MQTT identifiers)
const char *zb_group_id_str(uint64_t ieee, char out[ZB_GROUP_ID_STR_MAX])
{
    if (zb_is_group(ieee))
        snprintf(out, ZB_GROUP_ID_STR_MAX, "group_%u", (unsigned)zb_group_of(ieee));
    else
        snprintf(out, ZB_GROUP_ID_STR_MAX, "%016llx", (unsigned long long)ieee);
    return out;
}

bool zb_mqtt_parse_ieee(const char *s, int len, uint64_t *out)
{
    if (len != 16) return false;
    uint64_t v = 0;
    for (int i = 0; i < 16; i++)
    {
        char c = s[i];
        int n = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (n < 0) return false;
        v = (v << 4) | (uint64_t)n;
    }
    *out = v;
    return true;
}

static uint32_t now(void) { return s_io && s_io->now_ms ? s_io->now_ms() : 0; }
static const char *base(void) { return s_io && s_io->base ? s_io->base() : "xzg"; }
static int pub(const char *topic, const char *data, int retain)
{
    if (!s_io || !s_io->pub) return -1;
    return s_io->pub(topic, data, (int)strlen(data), 0, retain);
}
static void topic_dev(char *buf, size_t n, uint64_t ieee, const char *leaf)
{
    char id[ZB_GROUP_ID_STR_MAX];
    zb_group_id_str(ieee, id);
    snprintf(buf, n, "%s/zigbee/%s/%s", base(), id, leaf);
}

static uint32_t fnv(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h;
}

static slot_t *slot(uint64_t ieee, bool create)
{
    slot_t *fr = NULL;
    for (int i = 0; i < s_nslots; i++)
    {
        if (s_slots[i].used && s_slots[i].ieee == ieee) return &s_slots[i];
        if (!s_slots[i].used && !fr) fr = &s_slots[i];
    }
    if (!create) return NULL;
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

static bool take_token(uint32_t t)
{
    if (t - s_bucket_ms >= 1000) { s_bucket_ms = t; s_bucket_n = 0; }
    if (s_bucket_n >= ZB_MQTT_RATE) return false;
    s_bucket_n++;
    return true;
}

static char *state_payload(const zb_device_t *d)
{
    cJSON *o = d->state ? cJSON_Duplicate(d->state, true) : cJSON_CreateObject();
    if (!cJSON_GetObjectItemCaseSensitive(o, "linkQuality")) cJSON_AddNumberToObject(o, "linkQuality", d->lqi);
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    return s;
}

static bool retain_of(const zb_device_t *d)
{
    const cJSON *r = d->options ? cJSON_GetObjectItemCaseSensitive(d->options, "retain") : NULL;
    return !cJSON_IsFalse(r);
}

static bool is_event_key(const char *k) { return !strncmp(k, "action", 6) || !strncmp(k, "event", 5) || !strncmp(k, "scene", 5); }
// Momentary keys are published once and then dropped, so the next identical click is not deduplicated.
static bool has_events(const zb_device_t *d)
{
    for (const cJSON *it = d->state ? d->state->child : NULL; it; it = it->next)
        if (is_event_key(it->string)) return true;
    return false;
}
static void drop_events(zb_device_t *d)
{
    cJSON *it = d->state ? d->state->child : NULL;
    while (it)
    {
        cJSON *next = it->next;
        if (is_event_key(it->string)) cJSON_Delete(cJSON_DetachItemViaPointer(d->state, it));
        it = next;
    }
}

static void publish_now(zb_device_t *d, slot_t *sl, const char *payload, uint32_t h, uint32_t t)
{
    char topic[96];
    topic_dev(topic, sizeof(topic), d->ieee, "state");
    if (pub(topic, payload, retain_of(d)) >= 0)
    {
        s_st.published++;
        if (h == 0) // events: hash the state without them
        {
            drop_events(d);
            char *p2 = state_payload(d);
            h = p2 ? fnv(p2) : 1;
            free(p2);
        }
        sl->hash = h;
        sl->last_ms = t;
        sl->pending = false;
    }
    else
        sl->pending = true; // not connected: retry on tick
}

void zb_mqtt_publish_device(zb_device_t *d, bool force)
{
    if (!d || d->removed) return;
    slot_t *sl = slot(d->ieee, true);
    if (!sl) return;
    char *payload = state_payload(d);
    if (!payload) return;
    uint32_t h = has_events(d) ? 0 : fnv(payload), t = now();
    if (!force && h && sl->hash == h)
    {
        s_st.deduped++;
        sl->pending = false;
        free(payload);
        return;
    }
    if ((sl->last_ms && t - sl->last_ms < ZB_MQTT_MIN_MS && h != 0) || !take_token(t))
    {
        s_st.postponed++;
        sl->pending = true;
        free(payload);
        return;
    }
    publish_now(d, sl, payload, h, t);
    free(payload);
}

void zb_mqtt_publish_state(uint64_t ieee)
{
    if (s_core && s_core->find) zb_mqtt_publish_device(s_core->find(ieee), false);
}

void zb_mqtt_tick(void)
{
    zb_disc_homed_tick(); // HOMEd discovery: device scan + at most 5 definitions/s (no early return below)
    uint32_t t = now();
    for (int i = 0; i < s_nslots; i++)
    {
        slot_t *sl = &s_slots[i];
        if (!sl->used || !sl->pending || (sl->last_ms && t - sl->last_ms < ZB_MQTT_MIN_MS)) continue;
        zb_device_t *d = s_core && s_core->find ? s_core->find(sl->ieee) : NULL;
        if (!d) { sl->used = false; continue; }
        if (!take_token(t)) return;
        char *payload = state_payload(d);
        if (!payload) return;
        publish_now(d, sl, payload, has_events(d) ? 0 : fnv(payload), t);
        free(payload);
    }
}

void zb_mqtt_publish_avail(uint64_t ieee, bool online)
{
    char topic[96];
    topic_dev(topic, sizeof(topic), ieee, "avail");
    pub(topic, online ? "online" : "offline", 1);
}

// extra: optional JSON fields appended to the payload (NULL = none)
void zb_mqtt_publish_event(const char *event, uint64_t ieee, const char *extra)
{
    char topic[80], id[ZB_GROUP_ID_STR_MAX], buf[128];
    zb_group_id_str(ieee, id);
    snprintf(topic, sizeof(topic), "%s/zigbee/event", base());
    snprintf(buf, sizeof(buf), "{\"event\":\"%s\",\"ieee\":\"%s\"%s%s}", event, id, extra && *extra ? "," : "", extra ? extra : "");
    pub(topic, buf, 0);
}

void zb_mqtt_publish_status(void)
{
    char topic[80];
    snprintf(topic, sizeof(topic), "%s/zigbee/status", base());
    cJSON *o = s_core && s_core->status ? s_core->status() : NULL;
    if (!o) { o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "state", "down"); }
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (s) { pub(topic, s, 1); free(s); }
}

void zb_mqtt_remove(uint64_t ieee)
{
    char topic[96];
    topic_dev(topic, sizeof(topic), ieee, "state");
    pub(topic, "", 1);
    topic_dev(topic, sizeof(topic), ieee, "avail");
    pub(topic, "", 1);
    slot_t *sl = slot(ieee, false);
    if (sl) sl->used = false;
    zb_disc_remove(ieee); // discovery hook (line E / stage 6)
    zb_disc_homed_remove(ieee);
}

void zb_mqtt_on_connect(void)
{
    char t[80];
    if (!s_io || !s_io->sub) return;
    snprintf(t, sizeof(t), "%s/zigbee/+/set", base());
    s_io->sub(t, 0);
    snprintf(t, sizeof(t), "%s/zigbee/+/set/+", base());
    s_io->sub(t, 0);
    snprintf(t, sizeof(t), "%s/zigbee/cmd/+", base());
    s_io->sub(t, 0);
    zb_mqtt_publish_status();
    for (int i = 0; i < s_nslots; i++) if (s_slots[i].used) s_slots[i].pending = true; // re-send states (broker may be new)
    zb_disc_homed_connected(); // ... and HOMEd device definitions (retained)
}

// raw value of set/<prop>: JSON scalar/array if it parses, else string
static cJSON *raw_value(const char *data, int dlen)
{
    char *s = malloc((size_t)dlen + 1);
    if (!s) return NULL;
    memcpy(s, data, (size_t)dlen);
    s[dlen] = 0;
    cJSON *v = cJSON_Parse(s);
    if (!v || cJSON_IsObject(v)) { cJSON_Delete(v); v = cJSON_CreateString(s); }
    free(s);
    return v;
}

static char *dupn(const char *p, int n)
{
    char *s = malloc((size_t)n + 1);
    if (s) { memcpy(s, p, (size_t)n); s[n] = 0; }
    return s;
}

bool zb_mqtt_on_data(const char *topic, int tlen, const char *data, int dlen)
{
    char pre[72];
    int pl = snprintf(pre, sizeof(pre), "%s/zigbee/", base());
    if (tlen <= pl || strncmp(topic, pre, (size_t)pl)) return false;
    const char *rest = topic + pl;
    int rl = tlen - pl;
    if (rl > 4 && !strncmp(rest, "cmd/", 4))
    {
        char name[24];
        int nl = rl - 4;
        if (nl <= 0 || nl >= (int)sizeof(name)) { s_st.rx_bad++; return true; }
        memcpy(name, rest + 4, (size_t)nl);
        name[nl] = 0;
        char *js = dupn(data, dlen);
        cJSON *chk = js ? cJSON_Parse(js) : NULL;
        if (dlen && !cJSON_IsObject(chk)) s_st.rx_bad++;
        else if (s_core && s_core->cmd && s_core->cmd(name, dlen ? js : "{}") == 0) s_st.rx_cmd++;
        else s_st.rx_bad++;
        cJSON_Delete(chk);
        free(js);
        return true;
    }
    uint64_t ieee;
    int ilen = 16; // length of the device id in the topic
    if (rl > 6 && !strncmp(rest, "group_", 6)) // group_<id>
    {
        char *end;
        unsigned long id = strtoul(rest + 6, &end, 10);
        if (!id || id > 0xFFF7 || end == rest + 6 || end - rest >= rl || *end != '/') return false;
        ieee = zb_group_ieee((uint16_t)id);
        ilen = (int)(end - rest);
    }
    else if (rl < 20 || rest[16] != '/' || !zb_mqtt_parse_ieee(rest, 16, &ieee)) return false;
    const char *leaf = rest + ilen + 1;
    int ll = rl - ilen - 1;
    cJSON *values = NULL;
    if (ll == 3 && !strncmp(leaf, "set", 3))
    {
        char *js = dupn(data, dlen);
        values = js ? cJSON_Parse(js) : NULL;
        free(js);
        if (!cJSON_IsObject(values)) { cJSON_Delete(values); values = NULL; }
    }
    else if (ll > 4 && !strncmp(leaf, "set/", 4))
    {
        char *prop = dupn(leaf + 4, ll - 4);
        cJSON *v = raw_value(data, dlen);
        if (prop && v && !strchr(prop, '/')) { values = cJSON_CreateObject(); cJSON_AddItemToObject(values, prop, v); v = NULL; }
        cJSON_Delete(v);
        free(prop);
    }
    else
        return false; // state/avail echoes etc.
    if (!values || !values->child) { s_st.rx_bad++; cJSON_Delete(values); return true; }
    char *s = cJSON_PrintUnformatted(values);
    cJSON_Delete(values);
    if (s && s_core && s_core->set && s_core->set(ieee, 0, s) == 0) s_st.rx_set++;
    else s_st.rx_bad++;
    free(s);
    return true;
}
