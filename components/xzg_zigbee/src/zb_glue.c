// Integration glue (stage 1 PoC): core <-> library <-> handlers <-> MQTT.
// Everything here runs in the zb_core task except the MQTT set/cmd entry points (they post to the core queue).
#include <stdio.h>
#include <string.h>
#include "xzg_zigbee.h"
#include "zb_core.h"
#include "zb_handlers.h"
#include "zb_lib.h"
#include "zb_mqtt.h"
#include "zb_disc.h"
#include "../core/zb_port.h"
#include "../core/zb_core_int.h"
#include "../core/zb_trace.h"
#include "zb_zclf.h"
#include "zb_groups.h"
#include "zb_power.h"

static const char *TAG = "zb_glue";

static struct { uint64_t ieee; uint8_t ep, tries; uint32_t due; char json[96]; } s_pend;
static void sse_state(const zb_device_t *d);
static void rst_tick(uint32_t now) // homed "<property>ResetTimeout" for any property (handlers keep the timers)
{
    uint64_t ieee;
    char key[40];
    while (zb_handlers_reset_due(now, &ieee, key, sizeof(key))) {
        zb_device_t *d = zb_dev_find(ieee);
        if (d && !d->removed && zb_handlers_reset_apply(d, key)) {
            zb_trace_ev("%s %04x %s reset", d->name, d->nwk, key);
            d->st_dirty = true;
            sse_state(d);
            zb_mqtt_publish_device(d, false);
        }
    }
}
static uint32_t s_boot_ms;
static void keep_hashes(void);
static void read_scaling(zb_device_t *d);

// ---------------------------------------------------------------- HA discovery (line E, mqtt/disc_ha.c)
void zb_disc_publish(const zb_device_t *d) __attribute__((weak));
void zb_disc_tick(void) __attribute__((weak));
// core task: announce every device again (after MQTT (re)connect, discovery switched on)
void zb_disc_resend_hook(void)
{
    for (int i = 0; i < zb_dev_count(); i++)
        zb_disc_publish(zb_dev_at(i));
    for (int i = 0; i < zb_group_count(); i++)
        zb_disc_publish(zb_group_at(i));
}

// ---------------------------------------------------------------- SSE (/events, zb_* names of §4); main provides zb_sse_send
void zb_sse_send(const char *event, const char *json) __attribute__((weak));
static void sse(const char *ev, cJSON *j) // consumes j
{
    if (zb_sse_send && j) {
        char *s = cJSON_PrintUnformatted(j);
        if (s)
            zb_sse_send(ev, s);
        cJSON_free(s);
    }
    cJSON_Delete(j);
}
static void sse_state(const zb_device_t *d)
{
    if (!zb_sse_send || !d->state)
        return;
    cJSON *j = cJSON_CreateObject();
    char s[ZB_GROUP_ID_STR_MAX];
    zb_group_id_str(d->ieee, s); // "group_<id>" for a group
    cJSON_AddStringToObject(j, "ieee", s);
    cJSON_AddItemToObject(j, "values", cJSON_Duplicate(d->state, 1));
    cJSON_AddNumberToObject(cJSON_GetObjectItem(j, "values"), "linkQuality", d->lqi);
    sse("zb_state", j);
}
// extra: optional JSON fields of the event object (NULL = none)
static void sse_event_x(const char *ev, uint64_t ieee, const char *extra)
{
    if (!zb_sse_send)
        return;
    cJSON *j = extra ? cJSON_Parse(extra) : NULL;
    if (extra && !j)
        return;
    if (!j)
        j = cJSON_CreateObject();
    char s[ZB_GROUP_ID_STR_MAX];
    zb_group_id_str(ieee, s);
    cJSON_AddStringToObject(j, "event", ev);
    cJSON_AddStringToObject(j, "ieee", s);
    sse("zb_event", j);
}
static void sse_event(const char *ev, uint64_t ieee) { sse_event_x(ev, ieee, NULL); }

// ---------------------------------------------------------------- library
static struct { uint32_t hash; esp_err_t res; } s_lib_last[8]; // for the debug lookup
static unsigned s_lib_last_i;

static void lib_done(uint32_t hash, esp_err_t res, const zb_desc_t *d, void *ctx)
{
    (void)d;
    (void)ctx;
    s_lib_last[s_lib_last_i++ % 8].hash = hash;
    s_lib_last[(s_lib_last_i - 1) % 8].res = res;
    uint16_t r = res == ESP_OK ? 1 : res == ESP_ERR_NOT_FOUND ? 2 : (res == ESP_ERR_INVALID_STATE || res == ESP_ERR_NOT_SUPPORTED || res == ESP_ERR_INVALID_RESPONSE) ? 3 : 0;
    uint8_t b[4] = {hash, hash >> 8, hash >> 16, hash >> 24};
    zb_cmd_post(ZB_CMD_LIB_DONE, 0, r, b, 4);
}

// debug lookup (GET /api/zigbee/lib): no device needed, same chain as an interview
cJSON *zb_glue_lib_lookup(const char *manuf, const char *model)
{
    if (strlen(manuf) > ZB_LIB_MANUF_MAX || strlen(model) > ZB_LIB_MODEL_MAX)
        return NULL;
    uint32_t h = zb_lib_hash(manuf, model);
    char hs[9];
    zb_lib_hash_str(h, hs);
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "hash", hs);
    const zb_desc_t *d = zb_lib_get(h);
    if (d) {
        cJSON_AddStringToObject(j, "state", "ok");
        cJSON_AddStringToObject(j, "text", d->text);
        cJSON_AddStringToObject(j, "vendor", d->vendor);
        cJSON_AddStringToObject(j, "manuf", d->manuf);
        cJSON_AddStringToObject(j, "model", d->model);
        cJSON_AddNumberToObject(j, "props", d->n_prop);
        zb_lib_release(d);
    } else {
        esp_err_t last = ESP_OK;
        for (int i = 0; i < 8; i++)
            if (s_lib_last[i].hash == h)
                last = s_lib_last[i].res;
        if (last != ESP_OK) { // answered: report once, the next call asks again
            cJSON_AddStringToObject(j, "state", last == ESP_ERR_NOT_FOUND ? "missing" : esp_err_to_name(last));
            for (int i = 0; i < 8; i++)
                if (s_lib_last[i].hash == h)
                    s_lib_last[i].hash = 0;
        } else
            cJSON_AddStringToObject(j, "state", zb_lib_request(h, manuf, model) == ESP_OK ? "pending" : "busy");
    }
    zb_lib_stat_t st;
    zb_lib_status(&st);
    cJSON_AddNumberToObject(j, "reqs", st.reqs);
    cJSON_AddNumberToObject(j, "cached", st.cached);
    cJSON_AddNumberToObject(j, "neg", st.neg);
    cJSON_AddNumberToObject(j, "schema", st.schema);
    cJSON_AddNumberToObject(j, "cond", st.cond);
    return j;
}

// names of list (prop or act) for one endpoint, NULL-terminated; NULL when no description (generic)
static const char *const *names_for(const zb_device_t *d, uint8_t ep, bool act, const char **buf, int cap)
{
    const zb_desc_t *ds = (const zb_desc_t *)d->desc;
    if (!ds)
        return NULL;
    const zb_lib_ref_t *l = act ? ds->act : ds->prop;
    uint16_t n = act ? ds->n_act : ds->n_prop;
    int k = 0;
    for (uint16_t i = 0; i < n && k < cap - 1; i++)
        if (!ep || l[i].ep == ep || !l[i].ep)
            buf[k++] = l[i].name;
    buf[k] = NULL;
    return buf;
}

static const cJSON *desc_opt(const zb_device_t *d) { return d->desc ? ((const zb_desc_t *)d->desc)->options : NULL; }

static int tx(const zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len)
{
    if (zb_is_group(d->ieee)) // homed multicastRequest(id, groupId, src ep 1, dst ep 0xFF, cluster, payload)
        return zb_core_send_group(zb_group_of(d->ieee), 1, cluster, zcl, len) == ESP_OK ? 0 : -1;
    return zb_core_send_zcl(d, ep, cluster, zcl, len) == ESP_OK ? 0 : -1;
}

// homed ZigBee::groupAction: the action builds one frame from the key/value (no device options, like homed), sent
// once to the group. The group device carries the common exposes/actions of the members, so zb_handlers_set() with the
// group device = intersection of what the members accept. Returns the number of commands (<0 = nothing applicable).
int zb_glue_group_set(uint16_t id, const cJSON *values)
{
    const zb_device_t *g = zb_group_dev(zb_group_ieee(id));
    if (!g || !cJSON_IsObject(values))
        return -1;
    s_pend.ieee = 0;
    cJSON *v = cJSON_Duplicate(values, true);
    if (!v)
        return -1;
    const char *buf[ZB_LIB_MAX_REF + 1];
    int n = zb_handlers_set((zb_device_t *)g, 0, v, names_for(g, 0, true, buf, ZB_LIB_MAX_REF + 1));
    ZB_LOGI(TAG, "%s set: %d command(s) to group %u", g->name, n, id);
    cJSON_Delete(v);
    return n;
}

// ---------------------------------------------------------------- stage 2: bind + configure reporting from the description
void zb_diag_read_attrs(zb_device_t *d, uint8_t only_ep, uint16_t only_cl);
static void bind_report(zb_device_t *d)
{
    zb_diag_read_attrs(d, 0, 0); // homed reads the property attributes after the interview; also shows per-attribute status
    const zb_desc_t *ds = (const zb_desc_t *)d->desc;
    zb_adapter_info_t in;
    const zb_adapter_ops_t *a = zb_core_adapter();
    if (a->get_info(&in) != ESP_OK)
        return;
    uint8_t b[32];
    if (!ds) { // generic mode = homed recognizeDevice: bindings + reportings of the shared generic table
        read_scaling(d);
        for (int k = 0; k < d->n_ep; k++)
            for (int j = 0; d->ep[k].in && j < d->ep[k].n_in && d->ep[k].profile == 0x0104; j++) {
                uint16_t c = d->ep[k].in[j];
                const zb_generic_t *g = zb_generic_find(d, c);
                if (!g)
                    continue;
                if (g->bind) {
                    uint16_t n = zdo_build_bind(b, d->ieee, d->ep[k].ep, c, in.ieee, 1);
                    esp_err_t e = a->send_zdo(d->nwk, 0x0021, b, n);
                    ZB_LOGI(TAG, "%s generic bind ep %u cluster %04x: %s", d->name, d->ep[k].ep, c, esp_err_to_name(e));
                }
                for (int r = 0; r < g->n_rep; r++) {
                    const zb_generic_rep_t *x = &g->rep[r];
                    uint8_t z[24], *p = z;
                    *p++ = 0x00; *p++ = zb_core_tsn(); *p++ = 0x06; // configure reporting
                    *p++ = 0x00; *p++ = x->attr; *p++ = x->attr >> 8; *p++ = x->type;
                    *p++ = x->min; *p++ = x->min >> 8; *p++ = x->max; *p++ = x->max >> 8;
                    int vs = zclf_value_size(x->type, NULL, 8);
                    if (vs > 0 && vs <= 8) // analog types carry a reportable change
                        for (int q = 0; q < vs; q++)
                            *p++ = (uint8_t)(x->change >> (8 * (q < 4 ? q : 3)));
                    esp_err_t e = zb_core_send_zcl(d, d->ep[k].ep, c, z, p - z);
                    ZB_LOGI(TAG, "%s generic report ep %u %04x/%04x: %s", d->name, d->ep[k].ep, c, x->attr, esp_err_to_name(e));
                }
            }
        return;
    }
    for (uint16_t i = 0; i < ds->n_bind; i++) {
        uint16_t n = zdo_build_bind(b, d->ieee, ds->bind[i].ep, ds->bind[i].c, in.ieee, 1);
        esp_err_t e = a->send_zdo(d->nwk, 0x0021, b, n);
        ZB_LOGI(TAG, "%s bind ep %u cluster %04x: %s", d->name, ds->bind[i].ep, ds->bind[i].c, esp_err_to_name(e));
    }
    for (uint16_t i = 0; i < ds->n_rep; i++) {
        const zb_lib_rep_t *r = &ds->rep[i];
        uint8_t z[24], *p = z;
        *p++ = 0x00; *p++ = zb_core_tsn(); *p++ = 0x06; // configure reporting
        *p++ = 0x00; *p++ = r->a; *p++ = r->a >> 8; *p++ = r->t;
        *p++ = r->min; *p++ = r->min >> 8; *p++ = r->max; *p++ = r->max >> 8;
        int vs = zclf_value_size(r->t, NULL, 8);
        if (vs > 0 && vs <= 8) { // analog types carry a reportable change
            for (int k = 0; k < vs; k++)
                *p++ = (uint8_t)(((uint32_t)r->ch) >> (8 * (k < 4 ? k : 3)));
        }
        esp_err_t e = zb_core_send_zcl(d, r->ep, r->c, z, p - z);
        ZB_LOGI(TAG, "%s report ep %u %04x/%04x min %u max %u: %s", d->name, r->ep, r->c, r->a, r->min, r->max, esp_err_to_name(e));
    }
}

// ---------------------------------------------------------------- generic mode: scaling from the device
// 0x0B04 0x0600..0x0605 (AC voltage/current/power multiplier, divisor), 0x0702 0x0301/0x0302 (multiplier, divisor)
static void read_scaling(zb_device_t *d)
{
    for (int k = 0; k < d->n_ep; k++)
        for (int j = 0; j < d->ep[k].n_in; j++) {
            uint16_t c = d->ep[k].in[j];
            static const uint16_t el[] = {0x0600, 0x0601, 0x0602, 0x0603, 0x0604, 0x0605}, me[] = {0x0301, 0x0302};
            if (c != 0x0B04 && c != 0x0702)
                continue;
            uint8_t z[24];
            size_t n = zclf_build_read(z, sizeof(z), zb_core_tsn(), 0, c == 0x0B04 ? el : me, c == 0x0B04 ? 6 : 2);
            zb_core_send_zcl(d, d->ep[k].ep, c, z, n);
        }
}

typedef struct { int64_t v[8]; bool have[8]; } scal_t;
static void scal_cb(const zcl_attr_t *a, void *arg)
{
    scal_t *s = arg;
    int64_t v;
    int i = a->id >= 0x0600 && a->id <= 0x0605 ? a->id - 0x0600 : a->id == 0x0301 ? 6 : a->id == 0x0302 ? 7 : -1;
    if (i >= 0 && !a->status && zcl_attr_int(a, &v) && v > 0) {
        s->v[i] = v;
        s->have[i] = true;
    }
}

static void opt_div(zb_device_t *d, const char *k, scal_t *s, int mul, int div)
{
    if (!s->have[div] && !s->have[mul])
        return;
    double f = (double)(s->have[div] ? s->v[div] : 1) / (double)(s->have[mul] ? s->v[mul] : 1);
    if (!d->options)
        d->options = cJSON_CreateObject();
    cJSON_DeleteItemFromObject(d->options, k);
    cJSON_AddNumberToObject(d->options, k, f);
    ZB_LOGI(TAG, "%s: generic %s = %g", d->name, k, f);
}

static bool on_scaling(zb_device_t *d, const zb_evt_t *e)
{
    zcl_hdr_t h;
    if (d->desc || (e->cluster != 0x0B04 && e->cluster != 0x0702) || !zcl_parse_hdr(e->data, e->len, &h) || (h.fc & ZCL_FC_CLUSTER) ||
        h.cmd != ZCL_CMD_READ_ATTR_RSP)
        return false;
    scal_t s = {0};
    zcl_parse_attrs(h.cmd, e->data + h.hdr_len, e->len - h.hdr_len, scal_cb, &s);
    int got = 0;
    for (int i = 0; i < 8; i++)
        got += s.have[i];
    if (!got)
        return false;
    if (e->cluster == 0x0B04) {
        opt_div(d, "acVoltageDivider", &s, 0, 1);
        opt_div(d, "acCurrentDivider", &s, 2, 3);
        opt_div(d, "acPowerDivider", &s, 4, 5);
    } else
        opt_div(d, "energyDivider", &s, 6, 7);
    zb_core_save(d);
    return true;
}

// ---------------------------------------------------------------- hooks from the core
void zb_hook_aps_rx(zb_device_t *d, const zb_evt_t *e)
{
    if (e->profile != 0x0104 && e->profile != 0xC05E)
        return;
    if (!d->bound && (d->lib_state == ZB_LIB_OK || d->lib_state == ZB_LIB_GENERIC || d->lib_state == ZB_LIB_MISSING) && d->interview == ZB_IV_DONE) {
        d->bound = true; // first message after boot/library: (re)apply bindings + reporting
        bind_report(d);
    }
    const char *buf[ZB_LIB_MAX_REF + 1];
    const char *const *props = names_for(d, e->src_ep, false, buf, ZB_LIB_MAX_REF + 1);
    if (zb_diag_on_zcl(d, e) || on_scaling(d, e))
        return;
    zcl_hdr_t h;
    if (zcl_parse_hdr(e->data, e->len, &h) && !(h.fc & ZCL_FC_CLUSTER) && h.cmd == 0x07)
        ZB_LOGI(TAG, "%s cluster %04x configure reporting rsp: 0x%02x%s", d->name, e->cluster, e->len > h.hdr_len ? e->data[h.hdr_len] : 0,
                e->len > h.hdr_len + 1 ? " (per attribute)" : "");
    int n = zb_handlers_rx(d, e->src_ep, e->cluster, e->data, e->len, props);
    if (n > 0) {
        d->st_dirty = true;
        zb_group_on_state(d); // the groups of this endpoint show the last report
        if (s_pend.ieee == d->ieee)
            s_pend.ieee = 0; // the device answered the set
        sse_state(d); // before publish: MQTT removes event keys
        zb_mqtt_publish_device(d, false);
    }
}

void zb_hook_device_event(const zb_device_t *cd, const char *event)
{
    zb_device_t *d = (zb_device_t *)cd;
    if (!strcmp(event, "groupState")) { // MQTT is already published by groups.c; SSE = zb_state of the group device
        sse_state(d);
        return;
    }
    if (!strcmp(event, "groupRequest")) {
        uint16_t group;
        uint8_t status;
        char x[80];
        bool ok = zb_group_last(NULL, &group, &status);
        snprintf(x, sizeof(x), "\"groupId\":%u,\"success\":%s,\"status\":%u", group, ok ? "true" : "false", status);
        sse_event_x(event, d->ieee, x);
        zb_mqtt_publish_event(event, d->ieee, x);
        return;
    }
    if (!strcmp(event, "interviewFinished") || !strcmp(event, "library") || !strcmp(event, "joined") || !strcmp(event, "left"))
        zb_group_devices_changed(); // exposes / members of the groups
    if (strcmp(event, "updated") && strcmp(event, "library"))
        sse_event(event, d->ieee);
    if (strcmp(event, "left") && zb_sse_send) {
        cJSON *j = zb_dev_json(d, false);
        if (j && d->offline)
            cJSON_ReplaceItemInObject(j, "active", cJSON_CreateFalse());
        sse("zb_device", j);
    }
    if (!strcmp(event, "left")) {
        zb_mqtt_publish_event(event, d->ieee, NULL);
        zb_mqtt_remove(d->ieee); // also clears the HA discovery configs
        return;
    }
    if (zb_disc_publish && (!strcmp(event, "interviewFinished") || !strcmp(event, "library") || !strcmp(event, "updated")))
        zb_disc_publish(d); // interview done, description changed or renamed: HA configs (deduplicated inside)
    if (!strcmp(event, "joined") || !strcmp(event, "interviewFinished") || !strcmp(event, "interviewFailed") || !strcmp(event, "limitReached"))
        zb_mqtt_publish_event(event, d->ieee, NULL);
    if (!strcmp(event, "interviewFinished") || !strcmp(event, "joined")) {
        zb_mqtt_publish_avail(d->ieee, true);
        zb_mqtt_publish_device(d, true);
    }
    if (!strcmp(event, "updated") && d->active && !d->offline)
        zb_mqtt_publish_avail(d->ieee, true);
    if (!strcmp(event, "interviewFinished"))
        keep_hashes();
    if (!strcmp(event, "interviewFinished"))
        d->bound = false; // (re)interview: bindings/reporting again once the library answered
    if (!strcmp(event, "interviewFinished") && !zb_ps_battery(d->power_source))
        zb_group_restore(d->ieee); // homed configureDevice: groups of a mains device, 10 s later
    if (!strcmp(event, "library")) {
        if (d->lib_state == ZB_LIB_MISSING)
            zb_mqtt_publish_event("libraryMissing", d->ieee, NULL);
        if (d->lib_state != ZB_LIB_PENDING && d->interview == ZB_IV_DONE && d->active && !d->bound) {
            d->bound = true; // network is up: the device is active only after we heard it
            bind_report(d);
        }
        ZB_LOGI(TAG, "%s: library %s", d->name, d->lib_state == ZB_LIB_OK ? "ok" : d->lib_state == ZB_LIB_MISSING ? "missing" : "generic");
    }
}

void zb_hook_status(void)
{
    zb_mqtt_publish_status();
    if (zb_sse_send) {
        sse("zb_status", xzg_zigbee_status_json());
        cJSON *p = cJSON_CreateObject();
        cJSON_AddNumberToObject(p, "permitJoin", zb_core_permit_left());
        sse("zb_permit", p);
    }
    cJSON *st = xzg_zigbee_status_json();
    const cJSON *v = cJSON_GetObjectItem(st, "state");
    bool up = cJSON_IsString(v) && !strcmp(v->valuestring, "up");
    cJSON_Delete(st);
    if (!up)
        return;
    // network (re)started: mains devices get bindings/reporting again and a poll of their state (stage 2)
    for (int i = 0; i < zb_dev_count(); i++) {
        zb_device_t *d = zb_dev_at(i);
        if (d->bound || d->interview != ZB_IV_DONE || !d->rx_on_idle)
            continue;
        if (d->lib_state != ZB_LIB_PENDING && d->lib_state != ZB_LIB_NONE) {
            d->bound = true;
            bind_report(d);
        }
        for (int k = 0; k < d->n_ep; k++) // poll On/Off so that state is complete after a reboot
            for (int j = 0; j < d->ep[k].n_in; j++)
                if (d->ep[k].in[j] == 0x0006) {
                    static const uint16_t ids[] = {0x0000};
                    uint8_t z[8];
                    size_t n = zclf_build_read(z, sizeof(z), zb_core_tsn(), 0, ids, 1);
                    zb_core_send_zcl(d, d->ep[k].ep, 0x0006, z, n);
                }
    }
}

void zb_glue_set(zb_device_t *d, uint8_t ep, const char *json)
{
    if (strlen(json) < sizeof(s_pend.json)) { // resent once when the device does not report back (lost first frame after boot)
        s_pend.ieee = d->ieee;
        s_pend.ep = ep;
        s_pend.due = zb_ms() + 3000;
        s_pend.tries = 0;
        strcpy(s_pend.json, json);
    }
    cJSON *v = cJSON_Parse(json);
    if (!v)
        return;
    const char *buf[ZB_LIB_MAX_REF + 1];
    const char *const *acts = names_for(d, ep, true, buf, ZB_LIB_MAX_REF + 1);
    int n = zb_handlers_set(d, ep, v, acts);
    ZB_LOGI(TAG, "%s set %s: %d command(s)", d->name, json, n);
    cJSON_Delete(v);
}

static void keep_hashes(void)
{
    static uint32_t h[ZB_LIB_KEEP_MAX];
    size_t n = 0;
    for (int i = 0; i < zb_dev_count() && n < ZB_LIB_KEEP_MAX; i++)
        if (zb_dev_at(i)->lib_hash)
            h[n++] = zb_dev_at(i)->lib_hash;
    zb_lib_keep(h, n);
}

#include "zb_avail.h"
#define STATE_SAVE_MS 60000u

void zb_diag_cmd(const cJSON *j);
// User device options (homed options.json: user options win over the description). {"op":"options","ieee":..,
// "options":{"key":value,"gone":null}} merges into d->options (null deletes) and persists it in devdb.
static void set_options(const cJSON *j)
{
    uint64_t ieee = 0;
    const char *is = cJSON_GetStringValue(cJSON_GetObjectItem(j, "ieee"));
    const cJSON *o = cJSON_GetObjectItem(j, "options"), *it;
    zb_device_t *d = is && zb_ieee_parse(is, &ieee) ? zb_dev_find(ieee) : NULL;
    if (!d || !cJSON_IsObject(o))
        return;
    if (!d->options)
        d->options = cJSON_CreateObject();
    cJSON_ArrayForEach(it, o) {
        cJSON_DeleteItemFromObjectCaseSensitive(d->options, it->string);
        if (!cJSON_IsNull(it))
            cJSON_AddItemToObject(d->options, it->string, cJSON_Duplicate(it, 1));
    }
    ZB_LOGI(TAG, "%s: options updated", d->name);
    zb_trace_ev("%s %04x options updated", d->name, d->nwk);
    zb_devdb_save(d);
    zb_handlers_reset_forget(d->ieee); // new timeouts apply from now on
    zb_handlers_reset_restore(d);
    zb_core_notify(d, "updated");
}

void zb_glue_cmd(const char *json)
{
    cJSON *j = cJSON_Parse(json);
    const char *op = j ? cJSON_GetStringValue(cJSON_GetObjectItem(j, "op")) : NULL;
    if (op && !strcmp(op, "options"))
        set_options(j);
    else if (op && !strcmp(op, "group"))
        zb_group_cmd_core(j);
    else if (j)
        zb_diag_cmd(j);
    cJSON_Delete(j);
}

void zb_glue_tick(void) // 100 ms, core task
{
    zb_mqtt_tick();
    zb_diag_tick();
    if (zb_disc_tick)
        zb_disc_tick(); // HA discovery queue: 5 configs per second
    uint32_t now = zb_ms();
    rst_tick(now);
    if (s_pend.ieee && (int32_t)(now - s_pend.due) >= 0) {
        zb_device_t *d = zb_dev_find(s_pend.ieee);
        if (d && s_pend.tries++ < 1) {
            ZB_LOGW(TAG, "%s: no answer to set %s, resending", d->name, s_pend.json);
            cJSON *v = cJSON_Parse(s_pend.json);
            const char *buf[ZB_LIB_MAX_REF + 1];
            if (v)
                zb_handlers_set(d, s_pend.ep, v, names_for(d, s_pend.ep, true, buf, ZB_LIB_MAX_REF + 1));
            cJSON_Delete(v);
            s_pend.due = now + 3000;
        } else
            s_pend.ieee = 0;
    }
    static uint32_t last, ping_last;
    if (now - last < 1000)
        return;
    last = now;
    if (!ping_last || now - ping_last >= ZB_AVAIL_PING_MS) { // homed pingDevices: Read Basic 0x0000 of silent mains devices
        ping_last = now ? now : 1;
        for (int i = 0; i < zb_dev_count(); i++) {
            zb_device_t *d = zb_dev_at(i);
            if (!zb_avail_need_ping(now, d->seen_ms ? d->seen_ms : s_boot_ms, d->rx_on_idle, d->active, d->removed))
                continue;
            for (int k = 0; k < d->n_ep; k++)
                for (int j = 0; j < d->ep[k].n_in; j++)
                    if (d->ep[k].in[j] == 0x0000) {
                        uint8_t z[8];
                        uint16_t id = 0x0000;
                        size_t len = zclf_build_read(z, sizeof(z), zb_core_tsn(), 0, &id, 1);
                        esp_err_t e = zb_core_send_zcl(d, d->ep[k].ep, 0x0000, z, len);
                        ZB_LOGI(TAG, "%s: ping (read basic ep %u): %s", d->name, d->ep[k].ep, esp_err_to_name(e));
                        zb_trace_ev("%s %04x ping ep %u", d->name, d->nwk, d->ep[k].ep);
                    }
        }
    }
    for (int i = 0; i < zb_dev_count(); i++) {
        zb_device_t *d = zb_dev_at(i);
        if (d->removed)
            continue;
        zb_handlers_reset_restore(d); // active value restored from flash / library or options loaded later: still falls back
        uint32_t seen = d->seen_ms ? d->seen_ms : s_boot_ms;
        if (!d->offline && zb_avail_expired(now, seen, zb_avail_timeout_ms(d->options, d->rx_on_idle))) {
            d->offline = true;
            ZB_LOGW(TAG, "%s: offline (silent %lu s)", d->name, (unsigned long)((now - seen) / 1000));
            zb_trace_ev("%s %04x offline (silent %lu s)", d->name, d->nwk, (unsigned long)((now - seen) / 1000));
            zb_mqtt_publish_avail(d->ieee, false);
            zb_hook_device_event(d, "updated");
        }
        if (d->st_dirty && now - d->st_saved_ms > STATE_SAVE_MS) {
            d->st_dirty = false;
            d->st_saved_ms = now;
            zb_core_save(d);
        }
    }
}

// ---------------------------------------------------------------- MQTT core side (MQTT task -> queue)
static int m_set(uint64_t ieee, uint8_t ep, const char *values_json)
{
    return zb_cmd_post(ZB_CMD_SET, ieee, ep, values_json, strlen(values_json)) == ESP_OK ? 0 : -1;
}

static int m_cmd(const char *name, const char *json)
{
    cJSON *j = cJSON_Parse(json ? json : "{}");
    uint64_t ieee = 0;
    const cJSON *ie = cJSON_GetObjectItem(j, "ieee");
    if (cJSON_IsString(ie))
        zb_ieee_parse(ie->valuestring, &ieee);
    int r = -1;
    if (!strcmp(name, "permitJoin")) {
        const cJSON *t = cJSON_GetObjectItem(j, "time");
        r = zb_permit_join(cJSON_IsNumber(t) ? (t->valueint > 254 ? 254 : t->valueint < 0 ? 0 : t->valueint) : 180);
    } else if (ieee && !strcmp(name, "remove"))
        r = zb_cmd_post(ZB_CMD_REMOVE, ieee, 0, NULL, 0);
    else if (ieee && !strcmp(name, "reinterview"))
        r = zb_cmd_post(ZB_CMD_REINTERVIEW, ieee, 0, NULL, 0);
    else if (ieee && !strcmp(name, "rename")) {
        const cJSON *n = cJSON_GetObjectItem(j, "name");
        if (cJSON_IsString(n))
            r = zb_cmd_post(ZB_CMD_RENAME, ieee, 0, n->valuestring, strlen(n->valuestring));
    }
    cJSON_Delete(j);
    return r == ESP_OK ? 0 : -1;
}

static zb_device_t *find_any(uint64_t ieee) // device or group device (groups are published like devices)
{
    zb_device_t *d = zb_dev_find(ieee);
    return d ? d : (zb_device_t *)zb_group_dev(ieee);
}

static const zb_mqtt_core_t s_mcore = {.find = find_any, .set = m_set, .cmd = m_cmd, .status = xzg_zigbee_status_json};

void zb_glue_init(const char *lib_url)
{
    zb_handlers_set_tx(tx);
    zb_handlers_set_desc_opt(desc_opt);
    zb_mqtt_set_core(&s_mcore);
    char root[64];
    snprintf(root, sizeof(root), "%s/lib", zb_fs_root());
    zb_lib_cfg_t lc = {.url = lib_url, .root = root, .on_done = lib_done};
    if (zb_lib_init(&lc) != ESP_OK)
        ZB_LOGE(TAG, "library client start failed");
    s_boot_ms = zb_ms();
    keep_hashes();
    // devices restored from the DB: load their descriptions (from the cache, no network when cached)
    for (int i = 0; i < zb_dev_count(); i++) {
        zb_device_t *d = zb_dev_at(i);
        if (d->lib_hash && d->interview == ZB_IV_DONE && zb_lib_request(d->lib_hash, d->manuf, d->model) == ESP_OK)
            d->lib_state = ZB_LIB_PENDING;
    }
}

// ---------------------------------------------------------------- REST (api/zb_http.c weak symbols)
esp_err_t zb_core_permit_join(uint8_t seconds, uint64_t ieee)
{
    (void)ieee; // TODO stage 2: permit via one router
    return zb_permit_join(seconds);
}
esp_err_t zb_core_rename(uint64_t ieee, const char *name) { return zb_cmd_post(ZB_CMD_RENAME, ieee, 0, name, strlen(name)); }
esp_err_t zb_core_remove(uint64_t ieee, bool force)
{
    zb_evt_t e = {.type = ZB_EVT_CMD, .status = ZB_CMD_REMOVE, .ieee = ieee, .tsn = force}; // tsn = force: no leave
    return zb_core_post(&e);
}
esp_err_t zb_core_reinterview(uint64_t ieee) { return zb_cmd_post(ZB_CMD_REINTERVIEW, ieee, 0, NULL, 0); }
esp_err_t zb_core_set_values(uint64_t ieee, uint8_t ep, const cJSON *values)
{
    char *s = cJSON_PrintUnformatted(values);
    if (!s)
        return ESP_ERR_NO_MEM;
    esp_err_t e = zb_cmd_post(ZB_CMD_SET, ieee, ep, s, strlen(s));
    cJSON_free(s);
    return e;
}
cJSON *xzg_zigbee_devices_json(void)
{
    return zb_api_devices_json(); // locks inside
}
esp_err_t xzg_zigbee_device_json(uint64_t ieee, cJSON **out)
{
    *out = zb_api_device_json(ieee); // locks inside
    if (*out) {
        zb_core_lock();
        zb_device_t *d = zb_dev_find(ieee);
        if (d && d->state)
            cJSON_AddItemToObject(*out, "state", cJSON_Duplicate(d->state, true));
        const zb_desc_t *ds = d ? (const zb_desc_t *)d->desc : NULL;
        if (d) {
            // generic mode: the shared generic table (same exposes as HA/HOMEd discovery)
            cJSON *ex = ds ? cJSON_AddArrayToObject(*out, "exposes") : zb_expose_json(d);
            if (!ds) cJSON_AddItemToObject(*out, "exposes", ex);
            bool multi = ds && zb_fmt_multi_ep(ds);
            for (uint16_t i = 0; ds && i < ds->n_exp; i++) { // EXP of §4 from the description, options give unit/type
                cJSON *o = cJSON_CreateObject();
                cJSON_AddStringToObject(o, "name", ds->exp[i].name);
                cJSON_AddNumberToObject(o, "ep", ds->exp[i].ep);
                char k[40];
                cJSON_AddStringToObject(o, "key", zb_fmt_key(k, sizeof(k), ds->exp[i].name, ds->exp[i].ep, multi));
                const cJSON *op = ds->options ? cJSON_GetObjectItem(ds->options, ds->exp[i].name) : NULL, *it;
                cJSON_ArrayForEach(it, op) if (!strcmp(it->string, "unit") || !strcmp(it->string, "type") || !strcmp(it->string, "class") ||
                                                !strcmp(it->string, "enum") || !strcmp(it->string, "min") || !strcmp(it->string, "max"))
                    cJSON_AddItemToObject(o, it->string, cJSON_Duplicate(it, 1));
                cJSON_AddItemToArray(ex, o);
            }
            if (ds) {
                cJSON *de = cJSON_AddObjectToObject(*out, "desc");
                char h[9];
                zb_lib_hash_str(ds->hash, h);
                cJSON_AddStringToObject(de, "hash", h);
                cJSON_AddStringToObject(de, "text", ds->text);
                cJSON_AddStringToObject(de, "vendor", ds->vendor);
                if (ds->options)
                    cJSON_AddItemToObject(*out, "descOptions", cJSON_Duplicate(ds->options, 1));
            }
            cJSON_AddItemToObject(*out, "options", d->options ? cJSON_Duplicate(d->options, 1) : cJSON_CreateObject());
            cJSON_AddBoolToObject(*out, "online", !d->offline);
            cJSON_AddNumberToObject(*out, "manufCode", d->manuf_code);
        }
        zb_core_unlock();
    }
    return *out ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t zb_api_glue_cmd(const cJSON *j) // REST -> core queue
{
    char *s = cJSON_PrintUnformatted(j);
    if (!s)
        return ESP_ERR_NO_MEM;
    esp_err_t e = zb_cmd_post(ZB_CMD_GLUE, 0, 0, s, strlen(s));
    cJSON_free(s);
    return e;
}

// ---- Zigbee groups: REST accessors (weak symbols of api/zb_http.c) ----
cJSON *xzg_zigbee_groups_json(void) { return zb_groups_json(); }
cJSON *xzg_zigbee_group_json(uint16_t id) { return zb_group_json(id); }
esp_err_t zb_api_group_cmd(const cJSON *j, cJSON **out) { return zb_group_api(j, out); }
