// Zigbee groups (docs/ZIGBEE_INTERFACES.md §9): homed-service-zigbee mechanism.
//  - groupRequest: Add/Remove/RemoveAll/View/GetMembership on the Groups cluster of one device endpoint, one request at
//    a time, NETWORK_REQUEST_TIMEOUT / NETWORK_REQUEST_RETRIES; the endpoint group list follows the device answer.
//  - configureDevice -> restoreGroups: a mains device gets its groups again 10 s after the interview.
//  - groupAction: zb_glue.c (one action frame, APS multicast to the group).
//  - Each group is published like a device: a zb_device_t whose description is the intersection of the member exposes.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "zb_groups.h"
#include "zb_core_int.h"
#include "zb_trace.h"
#include "zb_zclf.h"
#include "zb_disc.h"
#include "zb_mqtt.h"
#include "zb_power.h"
#include "disc_homed.h"

#ifndef ZB_GROUP_REQ_TIMEOUT_MS
#define ZB_GROUP_REQ_TIMEOUT_MS 8000 // homed NETWORK_REQUEST_TIMEOUT
#endif
#ifndef ZB_GROUP_RESTORE_DELAY_MS
#define ZB_GROUP_RESTORE_DELAY_MS 10000 // homed configureDevice(): "groups will be restored in 10 seconds..."
#endif
#ifndef ZB_GROUP_API_WAIT_MS
#define ZB_GROUP_API_WAIT_MS 10000 // REST: "pending" when the device needs longer than this
#endif
#define REQ_TIMEOUT_MS ZB_GROUP_REQ_TIMEOUT_MS
#define REQ_RETRIES 2                   // homed NETWORK_REQUEST_RETRIES
#define RESTORE_DELAY_MS ZB_GROUP_RESTORE_DELAY_MS
#define API_WAIT_MS ZB_GROUP_API_WAIT_MS
#ifndef ZB_GROUP_TICK_MS
#define ZB_GROUP_TICK_MS 1000 // availability check of the groups
#endif

static const char *TAG = "zb_group";

typedef struct {
    uint16_t id;
    char name[48];
    zb_device_t *dev; // group device (stable address: the discovery keeps pointers), rebuilt in place
} group_t;
static group_t *s_g[ZB_GROUP_MAX];
static int s_n;

static struct {
    bool active, restore; // restore: part of restoreGroups()
    zb_device_t *d;
    uint8_t ep, op, tsn, tries;
    uint16_t group;
    uint32_t due, seq;
    bool ok;
    uint8_t status; // answer of the device to the last request
} s_req;

static struct { bool active; uint64_t ieee; int ei, gi; uint32_t due; } s_restore;
static struct { uint64_t ieee; uint16_t group; bool ok; uint8_t status; } s_last; // last finished request (events)

// REST waiter: the result of the last command, signalled by the core task
static struct { zb_sem_t *done; uint32_t seq; bool busy; char res[160]; uint32_t res_seq; } s_api;

static group_t *find(uint16_t id)
{
    for (int i = 0; i < s_n; i++)
        if (s_g[i]->id == id)
            return s_g[i];
    return NULL;
}

// ------------------------------------------------------------ persistence: <fs>/groups.json
static void save(void)
{
    cJSON *j = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(j, "groups");
    for (int i = 0; i < s_n; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "id", s_g[i]->id);
        cJSON_AddStringToObject(o, "name", s_g[i]->name);
        cJSON_AddItemToArray(a, o);
    }
    char *txt = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (!txt)
        return;
    char p[96], t[100];
    snprintf(p, sizeof(p), "%s/groups.json", zb_fs_root());
    snprintf(t, sizeof(t), "%s.tmp", p);
    FILE *f = fopen(t, "w");
    size_t len = strlen(txt), w = 0;
    if (f) {
        w = fwrite(txt, 1, len, f);
        fclose(f);
    }
    cJSON_free(txt);
    if (!f || w != len) {
        ZB_LOGE(TAG, "write %s failed", t);
        unlink(t);
        return;
    }
    unlink(p); // LittleFS rename does not replace on all versions (as devdb)
    rename(t, p);
}

static void load(void)
{
    char p[96];
    snprintf(p, sizeof(p), "%s/groups.json", zb_fs_root());
    FILE *f = fopen(p, "r");
    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = n > 0 && n <= 16384 ? zb_malloc((size_t)n + 1) : NULL;
    size_t r = b ? fread(b, 1, (size_t)n, f) : 0;
    fclose(f);
    if (!b)
        return;
    b[r] = 0;
    cJSON *j = cJSON_Parse(b), *it;
    zb_free(b);
    cJSON_ArrayForEach(it, cJSON_GetObjectItem(j, "groups")) {
        const cJSON *id = cJSON_GetObjectItem(it, "id"), *nm = cJSON_GetObjectItem(it, "name");
        if (cJSON_IsNumber(id) && id->valueint >= ZB_GROUP_ID_MIN && id->valueint <= ZB_GROUP_ID_MAX && s_n < ZB_GROUP_MAX && !find((uint16_t)id->valueint)) {
            group_t *g = zb_calloc(1, sizeof(*g));
            if (g) {
                g->id = (uint16_t)id->valueint;
                snprintf(g->name, sizeof(g->name), "%s", cJSON_IsString(nm) ? nm->valuestring : "");
                s_g[s_n++] = g;
            }
        }
    }
    cJSON_Delete(j);
    ZB_LOGI(TAG, "loaded %d groups", s_n);
}

// ------------------------------------------------------------ members
int zb_group_members(uint16_t id, zb_group_member_t *out, int max)
{
    int n = 0;
    for (int i = 0; i < zb_dev_count() && n < max; i++) {
        zb_device_t *d = zb_dev_at(i);
        if (!d || d->removed)
            continue;
        for (int k = 0; d->ep && k < d->n_ep && n < max; k++)
            if (zb_ep_group_has(&d->ep[k], id)) {
                out[n].d = d;
                out[n].ep = d->ep[k].ep;
                n++;
            }
    }
    return n;
}

// endpoints of d that are in the group, as a bit mask (endpoint < 32)
static uint32_t epmask(const zb_device_t *d, uint16_t id)
{
    uint32_t m = 0;
    for (int k = 0; d->ep && k < d->n_ep; k++)
        if (d->ep[k].ep < 32 && zb_ep_group_has(&d->ep[k], id))
            m |= 1u << d->ep[k].ep;
    return m;
}

// online = at least one member online; linkQuality = the weakest online member
static bool group_online(const group_t *g, uint8_t *lqi)
{
    bool any = false;
    unsigned min = 255;
    for (int i = 0; i < zb_dev_count(); i++) {
        const zb_device_t *d = zb_dev_at(i);
        if (!d || d->removed || !epmask(d, g->id) || !d->active || d->offline)
            continue;
        any = true;
        if (d->lqi && d->lqi < min)
            min = d->lqi;
    }
    *lqi = any && min != 255 ? (uint8_t)min : 0;
    return any;
}

// ------------------------------------------------------------ group device: exposes = intersection of the member exposes
typedef struct {
    zb_lib_ref_t exp[ZB_LIB_MAX_REF];
    cJSON *opt[ZB_LIB_MAX_REF]; // metadata of the expose (type/unit/class/state...), as "o" of a description
    bool rw[ZB_LIB_MAX_REF], seen[ZB_LIB_MAX_REF];
    uint16_t n;
    uint16_t cl[32]; // in-clusters common to all member endpoints
    uint8_t n_cl;
    bool first;
    uint32_t mask; // endpoints of the current device that are members
} isect_t;

static cJSON *opt_of(const zb_expose_t *x)
{
    cJSON *o = x->opt ? cJSON_Duplicate(x->opt, 1) : cJSON_CreateObject();
    if (!o)
        return NULL;
#define STR(k, v) if (v && !cJSON_HasObjectItem(o, k)) cJSON_AddStringToObject(o, k, v)
#define NUM(k, v) if (v && !cJSON_HasObjectItem(o, k)) cJSON_AddNumberToObject(o, k, v)
    STR("type", x->type);
    STR("unit", x->unit);
    STR("class", x->cls);
    STR("state", x->state);
    STR("access", x->access);
    NUM("min", x->min);
    NUM("max", x->max);
    NUM("step", x->step);
#undef STR
#undef NUM
    return o;
}

static void isect_cb(const zb_device_t *d, const zb_expose_t *x, void *arg)
{
    isect_t *c = arg;
    (void)d;
    if (x->ep >= 32 || !(c->mask & (1u << x->ep)))
        return; // another endpoint of the device
    cJSON *o = opt_of(x);
    if (!o)
        return;
    bool rw = x->access && strcmp(x->access, "r");
    if (c->first) {
        if (c->n < ZB_LIB_MAX_REF && strlen(x->name) <= ZB_LIB_NAME_MAX) {
            snprintf(c->exp[c->n].name, sizeof(c->exp[c->n].name), "%s", x->name);
            c->exp[c->n].ep = 1;
            c->opt[c->n] = o;
            c->rw[c->n] = rw;
            c->seen[c->n] = true;
            c->n++;
        } else
            cJSON_Delete(o);
        return;
    }
    for (uint16_t i = 0; i < c->n; i++)
        if (!strcmp(c->exp[i].name, x->name)) { // present here too: writable only when every member accepts it
            c->seen[i] = true;
            if (!rw)
                c->rw[i] = false;
            cJSON_Delete(o);
            return;
        }
    cJSON_Delete(o);
}

static bool has16(const uint16_t *a, uint8_t n, uint16_t v)
{
    for (int i = 0; a && i < n; i++)
        if (a[i] == v)
            return true;
    return false;
}

static void cl_intersect(isect_t *c, const uint16_t *in, uint8_t n)
{
    if (c->first) {
        for (int j = 0; in && j < n && c->n_cl < 32; j++)
            if (!has16(c->cl, c->n_cl, in[j]))
                c->cl[c->n_cl++] = in[j];
        return;
    }
    uint16_t keep[32];
    uint8_t k = 0;
    for (int i = 0; i < c->n_cl; i++)
        if (has16(in, n, c->cl[i]))
            keep[k++] = c->cl[i];
    memcpy(c->cl, keep, (size_t)k * 2);
    c->n_cl = k;
}

static int words(const char *s)
{
    int n = 0;
    for (; s && *s;) {
        while (*s == ' ') s++;
        if (!*s) break;
        n++;
        while (*s && *s != ' ') s++;
    }
    return n;
}

static void put_ref(zb_lib_ref_t *r, const char *name) // endpoint 1: keys of the group are not suffixed
{
    r->ep = 1;
    snprintf(r->name, sizeof(r->name), "%s", name);
}

static void dev_clear(zb_device_t *d)
{
    zb_dev_free_eps(d);
    if (d->desc) {
        zb_desc_t *ds = (zb_desc_t *)d->desc;
        if (ds->options)
            cJSON_Delete(ds->options); // first: its keys point into ds->exp
        zb_free(ds->exp);
        zb_free(ds->act);
        zb_free(ds->prop);
        zb_free(ds);
        d->desc = NULL;
    }
}

static void rebuild(group_t *g)
{
    zb_device_t *dev = g->dev;
    isect_t *c = zb_calloc(1, sizeof(*c));
    if (!c)
        return;
    c->first = true;
    for (int i = 0; i < zb_dev_count(); i++) {
        zb_device_t *d = zb_dev_at(i);
        uint32_t m = d && !d->removed && d->logical_type && d->interview == ZB_IV_DONE && d->lib_state != ZB_LIB_PENDING ? epmask(d, g->id) : 0;
        if (!m)
            continue;
        for (int k = 0; d->ep && k < d->n_ep; k++)
            if (m & (1u << d->ep[k].ep))
                cl_intersect(c, d->ep[k].in, d->ep[k].n_in);
        memset(c->seen, 0, sizeof(c->seen));
        c->mask = m;
        zb_expose_list(d, isect_cb, c);
        if (!c->first) { // drop the exposes the other members do not have
            uint16_t k = 0;
            for (uint16_t j = 0; j < c->n; j++) {
                if (!c->seen[j]) {
                    cJSON_Delete(c->opt[j]);
                    continue;
                }
                c->exp[k] = c->exp[j];
                c->opt[k] = c->opt[j];
                c->rw[k] = c->rw[j];
                k++;
            }
            c->n = k;
        }
        c->first = false;
    }
    // handlers of the description (what the discovery builders look up): a plain expose is its own property/action,
    // a "special" expose (homed-common) carries the property/action entries of its state keys
    zb_desc_t *ds = zb_calloc(1, sizeof(*ds));
    zb_lib_ref_t *exp = c->n && ds ? zb_calloc(c->n, sizeof(*exp)) : NULL;
    zb_lib_ref_t *act = NULL, *prop = NULL;
    cJSON *opts = cJSON_CreateObject();
    uint16_t n_act = 0, n_prop = 0;
    for (uint16_t i = 0; c->n && ds && i < c->n; i++) {
        const char *ro, *keys = zb_homed_special(c->exp[i].name, &ro);
        if (keys) { // rw keys: action when writable, else property; ro keys: property
            n_act = (uint16_t)(n_act + (c->rw[i] ? words(keys) : 0));
            n_prop = (uint16_t)(n_prop + (c->rw[i] ? 0 : words(keys)) + words(ro));
        } else {
            n_prop++;
            n_act = (uint16_t)(n_act + (c->rw[i] ? 1 : 0));
        }
    }
    act = ds ? zb_calloc(n_act ? n_act : 1, sizeof(*act)) : NULL;
    prop = ds ? zb_calloc(n_prop ? n_prop : 1, sizeof(*prop)) : NULL;
    bool ok = ds && opts && act && prop && (!c->n || exp);
    n_act = n_prop = 0;
    if (ok) {
        for (uint16_t i = 0; i < c->n; i++) {
            exp[i] = c->exp[i];
            cJSON_AddItemToObject(opts, exp[i].name, c->opt[i]); // cJSON keeps the key pointer: it must live as long as opts
            c->opt[i] = NULL;
            const char *ro, *keys = zb_homed_special(exp[i].name, &ro);
            if (!keys) {
                put_ref(&prop[n_prop++], exp[i].name);
                if (c->rw[i])
                    put_ref(&act[n_act++], exp[i].name);
                continue;
            }
            for (int pass = 0; pass < 2; pass++, keys = ro) // rw keys, then ro keys
                for (const char *p = keys; p && *p;) {
                    char k[ZB_LIB_NAME_MAX + 1];
                    int w = 0;
                    if (sscanf(p, "%30s%n", k, &w) != 1)
                        break;
                    p += w;
                    if (pass || !c->rw[i])
                        put_ref(&prop[n_prop++], k);
                    else
                        put_ref(&act[n_act++], k);
                }
        }
        if (!opts->child) {
            cJSON_Delete(opts);
            opts = NULL;
        }
        ds->n_exp = c->n;
        ds->exp = exp;
        ds->n_act = n_act;
        ds->act = act;
        ds->n_prop = n_prop;
        ds->prop = prop;
        ds->options = opts;
        opts = NULL; // committed to the description
        ds->hash = 0x47520000u | g->id; // part of the signature of the HOMEd definition
        snprintf(ds->manuf, sizeof(ds->manuf), "XZG");
        snprintf(ds->model, sizeof(ds->model), "Group");
        snprintf(ds->vendor, sizeof(ds->vendor), "XZG");
        snprintf(ds->text, sizeof(ds->text), "Zigbee group %u", (unsigned)g->id);

        cJSON *st = dev->state; // kept across rebuilds
        dev_clear(dev);
        memset(dev, 0, sizeof(*dev));
        dev->ieee = zb_group_ieee(g->id);
        dev->nwk = g->id;
        snprintf(dev->name, sizeof(dev->name), "%s", g->name);
        snprintf(dev->manuf, sizeof(dev->manuf), "XZG");
        snprintf(dev->model, sizeof(dev->model), "Group");
        dev->logical_type = 1; // not the coordinator: discovery announces it
        dev->power_source = ZB_PS_MAINS;
        dev->interview = ZB_IV_DONE;
        dev->active = dev->rx_on_idle = dev->bound = true;
        dev->lib_state = ZB_LIB_OK;
        dev->desc = ds;
        dev->state = st;
        zb_dev_set_ep(dev, 1, 0x0104, 0, c->cl, c->n_cl, NULL, 0);
        act = prop = NULL;
        for (cJSON *it = st ? st->child : NULL; it;) { // state keys that are no longer exposed
            cJSON *next = it->next;
            if (!zb_fmt_ref_find(ds->prop, ds->n_prop, 1, it->string) && !zb_fmt_ref_find(ds->act, ds->n_act, 1, it->string))
                cJSON_Delete(cJSON_DetachItemViaPointer(st, it));
            it = next;
        }
    }
    for (uint16_t i = 0; i < c->n; i++)
        cJSON_Delete(c->opt[i]);
    if (!ok) {
        zb_free(exp);
        zb_free(act);
        zb_free(prop);
        zb_free(ds);
    }
    cJSON_Delete(opts);
    zb_free(c);
}

// ------------------------------------------------------------ state of a group = last report of a member
// A plain expose copies its own state key; a "special" expose (homed-common: light, switch, cover, ...) copies all
// its state keys. Keys of exposes that are not in the intersection stay out.
static void copy_key(group_t *g, const char *name, const cJSON *v, bool *changed)
{
    cJSON *st = g->dev->state ? g->dev->state : (g->dev->state = cJSON_CreateObject());
    if (!st)
        return;
    const cJSON *old = cJSON_GetObjectItemCaseSensitive(st, name);
    if (old && cJSON_Compare(old, v, true))
        return;
    cJSON *tmp = cJSON_CreateObject(), *own, *item;
    if (tmp)
        cJSON_AddItemToObject(tmp, name, cJSON_Duplicate(v, true));
    own = tmp ? cJSON_Duplicate(tmp, true) : NULL; // copies the key too (cJSON itself keeps the pointer only)
    cJSON_Delete(tmp);
    item = own ? cJSON_DetachItemFromObjectCaseSensitive(own, name) : NULL;
    cJSON_Delete(own);
    if (!item)
        return;
    cJSON_DeleteItemFromObjectCaseSensitive(st, name);
    cJSON_AddItemToObject(st, item->string, item);
    *changed = true;
}

typedef struct { group_t *g; uint32_t mask; bool changed; const char *name; } sync_t;
static void sync_cb(const zb_device_t *d, const zb_expose_t *x, void *arg)
{
    sync_t *s = arg;
    if (x->ep >= 32 || !(s->mask & (1u << x->ep)) || !d->state || strcmp(s->name, x->name))
        return;
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(d->state, x->key);
    if (v)
        copy_key(s->g, s->name, v, &s->changed);
}

static bool sync_state(zb_device_t *d, group_t *g)
{
    uint32_t mask = epmask(d, g->id);
    const zb_desc_t *ds = g->dev->desc;
    if (!mask || !ds || !d->state)
        return false;
    bool changed = false;
    for (uint16_t i = 0; i < ds->n_exp; i++) {
        const char *name = ds->exp[i].name, *ro;
        const char *keys = zb_homed_special(name, &ro);
        if (!keys) {
            sync_t s = {g, mask, false, name};
            zb_expose_list(d, sync_cb, &s);
            changed = changed || s.changed;
            continue;
        }
        for (int pass = 0; pass < 2; pass++, keys = ro) // rw keys, then ro keys
            for (const char *p = keys; p && *p;) {
                char k[ZB_LIB_NAME_MAX + 1], ke[ZB_LIB_NAME_MAX + 4];
                int n = 0;
                if (sscanf(p, "%30s%n", k, &n) != 1) // longest homed property name: 30 chars
                    break;
                p += n;
                for (int e = 1; e < 32; e++) { // member endpoints of the device: "<key>_<ep>" (multi) or "<key>"
                    if (!(mask & (1u << e)))
                        continue;
                    snprintf(ke, sizeof(ke), "%s_%d", k, e);
                    const cJSON *v = cJSON_GetObjectItemCaseSensitive(d->state, ke);
                    if (!v)
                        v = cJSON_GetObjectItemCaseSensitive(d->state, k);
                    if (v)
                        copy_key(g, k, v, &changed);
                }
            }
    }
    return changed;
}

// membership / exposes of a group changed: rebuild + announce
static void announce(group_t *g)
{
    for (int i = 0; i < zb_dev_count(); i++) {
        zb_device_t *d = zb_dev_at(i);
        if (d && !d->removed)
            sync_state(d, g);
    }
    zb_disc_publish(g->dev);
    zb_mqtt_publish_device(g->dev, true);
    zb_core_notify(g->dev, "updated");
}

void zb_group_on_state(const zb_device_t *cd)
{
    zb_device_t *d = (zb_device_t *)cd;
    for (int i = 0; i < s_n; i++)
        if (sync_state(d, s_g[i])) {
            zb_mqtt_publish_device(s_g[i]->dev, false);
            zb_core_notify(s_g[i]->dev, "groupState");
        }
}

void zb_group_devices_changed(void)
{
    for (int i = 0; i < s_n; i++) {
        rebuild(s_g[i]);
        announce(s_g[i]);
    }
}

// ------------------------------------------------------------ groupRequest (homed ZigBee::groupRequest)
static void api_reply(uint32_t seq, bool ok, uint8_t status, const char *err)
{
    if (!seq || !s_api.busy || !s_api.done)
        return;
    snprintf(s_api.res, sizeof(s_api.res), "{\"ok\":%s,\"status\":%u%s%s%s}", ok ? "true" : "false", status, err ? ",\"error\":\"" : "",
             err ? err : "", err ? "\"" : "");
    s_api.res_seq = seq;
    zb_sem_give(s_api.done);
}

static void request_done(bool ok, uint8_t status)
{
    bool restore = s_req.restore;
    zb_device_t *d = s_req.d;
    uint32_t seq = s_req.seq;
    s_req.active = s_req.restore = false;
    s_req.ok = ok;
    s_req.status = status;
    s_last.ieee = d ? d->ieee : 0;
    s_last.group = s_req.group;
    s_last.ok = ok;
    s_last.status = status;
    ZB_LOGI(TAG, "%s ep %u group %u request %s (status 0x%02x)", d->name, s_req.ep, s_req.group, ok ? "done" : "failed", status);
    zb_core_notify(d, "groupRequest");
    api_reply(seq, ok, status, ok ? NULL : "failed");
    if (!restore)
        return;
    if (!ok) {
        s_restore.active = false;
        ZB_LOGW(TAG, "%s groups restore failed", d->name);
        return;
    }
    s_restore.gi++;
    s_restore.due = zb_ms();
}

static esp_err_t send_req(void)
{
    uint8_t z[8], cmd = s_req.op == ZB_GROUP_OP_ADD         ? ZCL_GROUP_ADD
                              : s_req.op == ZB_GROUP_OP_REMOVE ? ZCL_GROUP_REMOVE
                              : s_req.op == ZB_GROUP_OP_REMOVE_ALL ? ZCL_GROUP_REMOVE_ALL
                              : s_req.op == ZB_GROUP_OP_VIEW ? ZCL_GROUP_VIEW
                                                             : ZCL_GROUP_GET_MEMBERSHIP;
    s_req.tsn = zb_core_tsn();
    size_t n = zcl_build_group(z, sizeof(z), s_req.tsn, cmd, s_req.group);
    return zb_core_send_zcl(s_req.d, s_req.ep, ZCL_CLUSTER_GROUPS, z, n);
}

// homed groupControl refuses unknown, removed, inactive devices and the coordinator; ep 0 = the endpoint with the
// Groups cluster (else the first one)
static esp_err_t request_start(zb_device_t *d, uint8_t ep, uint16_t group, zb_group_op_t op, uint32_t seq, bool restore)
{
    if (s_req.active)
        return ESP_ERR_INVALID_STATE;
    if (!d)
        return ESP_ERR_NOT_FOUND;
    if (d->removed || !d->active || !d->logical_type)
        return ESP_ERR_INVALID_STATE;
    zb_endpoint_t *pe = NULL;
    for (int k = 0; d->ep && k < d->n_ep; k++)
        if (d->ep[k].ep == ep || (!pe && !ep && has16(d->ep[k].in, d->ep[k].n_in, ZCL_CLUSTER_GROUPS)))
            pe = &d->ep[k];
    if (!pe && !ep && d->n_ep)
        pe = &d->ep[0];
    if (!pe)
        return ESP_ERR_INVALID_ARG;
    memset(&s_req, 0, sizeof(s_req));
    s_req.d = d;
    s_req.ep = pe->ep;
    s_req.group = group;
    s_req.op = (uint8_t)op;
    s_req.seq = seq;
    s_req.restore = restore;
    s_req.due = zb_ms() + REQ_TIMEOUT_MS;
    esp_err_t e = send_req();
    if (e != ESP_OK) {
        memset(&s_req, 0, sizeof(s_req));
        return e;
    }
    s_req.active = true;
    return ESP_OK;
}

void zb_group_forget(zb_device_t *d)
{
    if (s_req.d == d)
        s_req.active = s_req.restore = false;
    if (s_restore.ieee == d->ieee)
        s_restore.active = false;
}

void zb_group_on_zcl(zb_device_t *d, const zb_evt_t *e)
{
    if (e->cluster != ZCL_CLUSTER_GROUPS || e->len < 3)
        return;
    zcl_hdr_t h;
    zcl_group_rsp_t r;
    if (!zcl_parse_hdr(e->data, e->len, &h) || !(h.fc & ZCL_FC_DIR_SRV2CLI)) // answers of the server
        return;
    bool mine = s_req.active && s_req.d == d && s_req.ep == e->src_ep && s_req.tsn == h.tsn;
    zb_endpoint_t *pe = NULL;
    for (int k = 0; d->ep && k < d->n_ep; k++)
        if (d->ep[k].ep == e->src_ep)
            pe = &d->ep[k];
    if (zcl_parse_group_rsp(e->data, e->len, &h, &r)) {
        if (r.cmd == ZCL_GROUP_ADD || r.cmd == ZCL_GROUP_REMOVE) {
            const char *what = r.cmd == ZCL_GROUP_ADD ? "added" : "removed";
            if (r.status == ZCL_GROUP_STATUS_NO_SPACE)
                ZB_LOGW(TAG, "%s ep %u group %u not added, no free space available", d->name, e->src_ep, r.group);
            else if (r.status == ZCL_GROUP_STATUS_DUPLICATE)
                ZB_LOGW(TAG, "%s ep %u group %u already added", d->name, e->src_ep, r.group);
            else if (r.status == ZCL_GROUP_STATUS_NOT_FOUND)
                ZB_LOGW(TAG, "%s ep %u group %u not found", d->name, e->src_ep, r.group);
            else if (r.status)
                ZB_LOGW(TAG, "%s ep %u group %u response status 0x%02x", d->name, e->src_ep, r.group, r.status);
            else
                ZB_LOGI(TAG, "%s ep %u group %u successfully %s", d->name, e->src_ep, r.group, what);
            if (pe && r.status != ZCL_GROUP_STATUS_NO_SPACE) { // homed: the list follows the answer (0x89 = not added)
                if (r.cmd == ZCL_GROUP_ADD)
                    zb_ep_group_add(pe, r.group);
                else
                    zb_ep_group_remove(pe, r.group);
                zb_core_save(d);
                group_t *g = find(r.group);
                if (g)
                    rebuild(g), announce(g);
            }
            if (mine && r.group == s_req.group && (s_req.op == ZB_GROUP_OP_ADD) == (r.cmd == ZCL_GROUP_ADD))
                request_done(true, r.status);
        } else if (r.cmd == ZCL_GROUP_VIEW) {
            ZB_LOGI(TAG, "%s ep %u group %u view: status 0x%02x, name %.*s", d->name, e->src_ep, r.group, r.status, r.name_len, r.name);
            if (mine && s_req.op == ZB_GROUP_OP_VIEW && r.group == s_req.group)
                request_done(true, r.status);
        } else if (r.cmd == ZCL_GROUP_GET_MEMBERSHIP && mine && s_req.op == ZB_GROUP_OP_MEMBERSHIP) {
            uint16_t ids[64];
            uint8_t n = r.n_list < 64 ? r.n_list : 64;
            for (uint8_t i = 0; i < n; i++)
                ids[i] = (uint16_t)(r.list[2 * i] | (r.list[2 * i + 1] << 8));
            if (pe) {
                zb_ep_group_set(pe, ids, n);
                zb_core_save(d);
                for (int i = 0; i < s_n; i++)
                    rebuild(s_g[i]), announce(s_g[i]);
            }
            ZB_LOGI(TAG, "%s ep %u group membership: %u group(s), capacity %u", d->name, e->src_ep, r.n_list, r.capacity);
            request_done(true, 0);
        }
        return;
    }
    // Remove All Groups is answered with a default response (homed: replyReceived)
    if (!(h.fc & ZCL_FC_CLUSTER) && h.cmd == ZCL_CMD_DEFAULT_RSP && e->len >= h.hdr_len + 2 && e->data[h.hdr_len] == ZCL_GROUP_REMOVE_ALL) {
        uint8_t st = e->data[h.hdr_len + 1];
        ZB_LOGI(TAG, "%s ep %u remove all groups: default response 0x%02x", d->name, e->src_ep, st);
    if (mine && s_req.op == ZB_GROUP_OP_REMOVE_ALL) {
        if (!st && pe) {
                zb_ep_group_set(pe, NULL, 0);
                zb_core_save(d);
                for (int i = 0; i < s_n; i++)
                    rebuild(s_g[i]), announce(s_g[i]);
            }
            request_done(!st, st);
        }
    }
}

// ------------------------------------------------------------ restoreGroups (homed): groups of a mains device, one after the other
static void restore_step(void)
{
    zb_device_t *d = zb_dev_find(s_restore.ieee);
    if (!d || d->removed) {
        s_restore.active = false;
        return;
    }
    for (; s_restore.ei < d->n_ep; s_restore.ei++, s_restore.gi = 0) {
        const zb_endpoint_t *e = &d->ep[s_restore.ei];
        if (s_restore.gi >= e->n_grp)
            continue;
        if (request_start(d, e->ep, e->grp[s_restore.gi], ZB_GROUP_OP_ADD, 0, true) == ESP_OK)
            return; // goes on in request_done()
        s_restore.active = false;
        ZB_LOGW(TAG, "%s groups restore failed", d->name);
        return;
    }
    s_restore.active = false;
}

esp_err_t zb_group_restore(uint64_t ieee)
{
    zb_device_t *d = zb_dev_find(ieee);
    if (!d)
        return ESP_ERR_NOT_FOUND;
    bool any = false;
    for (int k = 0; d->ep && k < d->n_ep; k++)
        any = any || d->ep[k].n_grp > 0;
    if (!any || d->removed)
        return ESP_ERR_INVALID_STATE;
    s_restore.ieee = ieee;
    s_restore.ei = s_restore.gi = 0;
    s_restore.due = zb_ms() + RESTORE_DELAY_MS;
    s_restore.active = true;
    ZB_LOGI(TAG, "%s groups will be restored in %u seconds...", d->name, RESTORE_DELAY_MS / 1000);
    return ESP_OK;
}

bool zb_group_last(uint64_t *ieee, uint16_t *group, uint8_t *status)
{
    if (ieee) *ieee = s_last.ieee;
    if (group) *group = s_last.group;
    if (status) *status = s_last.status;
    return s_last.ok;
}

// ------------------------------------------------------------ tick (100 ms, core task)
void zb_group_tick(uint32_t now)
{
    if (s_req.active && (int32_t)(now - s_req.due) >= 0) {
        if (s_req.tries++ < REQ_RETRIES && send_req() == ESP_OK) { // homed: NETWORK_REQUEST_RETRIES more tries
            s_req.due = now + REQ_TIMEOUT_MS;
            ZB_LOGW(TAG, "%s ep %u group %u request again (try %u)", s_req.d->name, s_req.ep, s_req.group, s_req.tries + 1);
        } else
            request_done(false, 0xFF);
    }
    if (s_restore.active && !s_req.active && (int32_t)(now - s_restore.due) >= 0)
        restore_step();
    static uint32_t last;
    if (now - last < ZB_GROUP_TICK_MS)
        return;
    last = now;
    for (int i = 0; i < s_n; i++) { // availability of a group: online while a member is online
        group_t *g = s_g[i];
        uint8_t lqi;
        bool on = group_online(g, &lqi);
        bool lq = lqi != g->dev->lqi;
        if (on == !g->dev->offline && !lq)
            continue;
        g->dev->offline = !on;
        g->dev->lqi = lqi;
        zb_mqtt_publish_avail(g->dev->ieee, on);
        zb_mqtt_publish_device(g->dev, true);
        zb_core_notify(g->dev, "updated");
    }
}

// ------------------------------------------------------------ definitions
static void delete_group(group_t *g)
{
    zb_mqtt_remove(g->dev->ieee); // retained state/avail + discovery
    for (int i = 0; i < zb_dev_count(); i++) { // membership records of the devices
        zb_device_t *d = zb_dev_at(i);
        bool ch = false;
        for (int k = 0; d && d->ep && k < d->n_ep; k++)
            ch = zb_ep_group_remove(&d->ep[k], g->id) || ch;
        if (ch)
            zb_core_save(d);
    }
    dev_clear(g->dev);
    if (g->dev->state)
        cJSON_Delete(g->dev->state);
    zb_free(g->dev);
    for (int i = 0; i < s_n; i++)
        if (s_g[i] == g) {
            memmove(&s_g[i], &s_g[i + 1], (size_t)(s_n - i - 1) * sizeof(*s_g));
            s_n--;
        }
    zb_free(g);
    save();
}

static esp_err_t create_group(uint16_t id, const char *name)
{
    group_t *g = find(id);
    if (!g) {
        if (s_n >= ZB_GROUP_MAX)
            return ESP_ERR_NO_MEM;
        g = zb_calloc(1, sizeof(*g));
        zb_device_t *dev = zb_calloc(1, sizeof(*dev));
        if (!g || !dev) {
            zb_free(g);
            zb_free(dev);
            return ESP_ERR_NO_MEM;
        }
        g->id = id;
        g->dev = dev;
        s_g[s_n++] = g;
    }
    snprintf(g->name, sizeof(g->name), "%s", name ? name : "");
    rebuild(g);
    announce(g);
    save();
    ZB_LOGI(TAG, "group %u defined: %s", id, g->name);
    return ESP_OK;
}

// ------------------------------------------------------------ REST/MQTT commands
// zb core task: {"action":"create"|"delete"|"member"|"set"|"restore","id","name"?,"ieee"?,"ep"?,"cmd"?,"force"?,"values"?,"seq"}
void zb_group_cmd_core(const cJSON *j)
{
    const char *a = cJSON_GetStringValue(cJSON_GetObjectItem(j, "action"));
    const cJSON *idv = cJSON_GetObjectItem(j, "id"), *seqv = cJSON_GetObjectItem(j, "seq");
    uint16_t id = cJSON_IsNumber(idv) ? (uint16_t)idv->valueint : 0;
    uint32_t seq = cJSON_IsNumber(seqv) ? (uint32_t)seqv->valueint : 0;
    const char *err = "badRequest";
    esp_err_t e = ESP_ERR_INVALID_ARG;
    group_t *g = id ? find(id) : NULL;
    if (!a) {
    } else if (!strcmp(a, "create")) {
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(j, "name"));
        if (id < ZB_GROUP_ID_MIN || id > ZB_GROUP_ID_MAX || (name && strlen(name) >= sizeof(((group_t *)0)->name)))
            e = ESP_ERR_INVALID_ARG;
        else
            e = create_group(id, name), err = "noMemory";
    } else if (!strcmp(a, "delete")) {
        if (!g)
            e = ESP_ERR_NOT_FOUND, err = "notFound";
        else {
            delete_group(g);
            e = ESP_OK;
        }
    } else if (!strcmp(a, "member")) {
        const char *cmd = cJSON_GetStringValue(cJSON_GetObjectItem(j, "cmd"));
        const cJSON *epv = cJSON_GetObjectItem(j, "ep");
        uint64_t ieee = 0;
        zb_ieee_parse(cJSON_GetStringValue(cJSON_GetObjectItem(j, "ieee")), &ieee);
        zb_device_t *d = ieee ? zb_dev_find(ieee) : NULL;
        if (!g || !d)
            e = ESP_ERR_NOT_FOUND, err = "notFound";
        else if (cmd && !strcmp(cmd, "remove") && cJSON_IsTrue(cJSON_GetObjectItem(j, "force"))) {
            for (int k = 0; d->ep && k < d->n_ep; k++) // without asking the device (offline / gone)
                if ((!cJSON_IsNumber(epv) || epv->valueint == d->ep[k].ep) && zb_ep_group_remove(&d->ep[k], id))
                    zb_core_save(d);
            rebuild(g);
            announce(g);
            e = ESP_OK;
        } else {
            zb_group_op_t op = cmd && !strcmp(cmd, "add") ? ZB_GROUP_OP_ADD : cmd && !strcmp(cmd, "remove") ? ZB_GROUP_OP_REMOVE
                                   : cmd && !strcmp(cmd, "removeAll") ? ZB_GROUP_OP_REMOVE_ALL : cmd && !strcmp(cmd, "view") ? ZB_GROUP_OP_VIEW
                                   : cmd && !strcmp(cmd, "membership") ? ZB_GROUP_OP_MEMBERSHIP : 255;
            if (op == 255)
                cmd = NULL;
            if (!cmd || cmd[0] == 0)
                e = ESP_ERR_INVALID_ARG;
            else if (cJSON_IsNumber(epv) && (epv->valueint < 1 || epv->valueint > 240))
                e = ESP_ERR_INVALID_ARG;
            else {
                e = request_start(d, cJSON_IsNumber(epv) ? (uint8_t)epv->valueint : 0, id, op, seq, false);
                if (e == ESP_OK)
                    return; // the answer of the device completes it
                if (e == ESP_ERR_INVALID_STATE && !s_req.active)
                    err = "inactive";
                else if (e == ESP_ERR_INVALID_STATE)
                    err = "busy";
                else if (e == ESP_ERR_INVALID_ARG)
                    err = "badRequest";
                else
                    err = "failed";
            }
        }
    } else if (!strcmp(a, "set")) {
        const cJSON *v = cJSON_GetObjectItem(j, "values");
        if (!g || !cJSON_IsObject(v))
            e = g ? ESP_ERR_INVALID_ARG : ESP_ERR_NOT_FOUND, err = "badRequest";
        else if (!zb_glue_group_set)
            e = ESP_ERR_NOT_SUPPORTED, err = "notSupported";
        else {
            int n = zb_glue_group_set(id, v); // <0 = nothing applicable
            e = n < 0 ? ESP_ERR_INVALID_ARG : ESP_OK;
        }
    } else if (!strcmp(a, "restore")) {
        uint64_t ieee = 0;
        zb_ieee_parse(cJSON_GetStringValue(cJSON_GetObjectItem(j, "ieee")), &ieee);
        e = zb_group_restore(ieee);
        if (e == ESP_ERR_NOT_FOUND)
            err = "notFound";
    }
    api_reply(seq, e == ESP_OK, 0, e == ESP_OK ? NULL : err);
}

esp_err_t zb_group_api(const cJSON *cmd, cJSON **out)
{
    if (!s_api.done)
        return ESP_ERR_NOT_SUPPORTED;
    uint32_t deadline = zb_ms() + API_WAIT_MS;
    zb_core_lock();
    if (s_api.busy) {
        zb_core_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    s_api.busy = true;
    s_api.res[0] = 0;
    uint32_t seq = ++s_api.seq;
    zb_sem_reset(s_api.done);
    zb_core_unlock();
    cJSON *c = cJSON_Duplicate(cmd, true);
    char *s = NULL;
    esp_err_t e = ESP_ERR_NO_MEM;
    if (c) {
        cJSON_AddStringToObject(c, "op", "group");
        cJSON_AddNumberToObject(c, "seq", seq);
        s = cJSON_PrintUnformatted(c);
    }
    cJSON_Delete(c);
    if (s) {
        e = zb_cmd_post(ZB_CMD_GLUE, 0, 0, s, strlen(s));
        cJSON_free(s);
    }
    while (e == ESP_OK) {
        int32_t left = (int32_t)(deadline - zb_ms());
        if (left <= 0 || !zb_sem_take(s_api.done, (uint32_t)left))
            break;
        zb_core_lock();
        bool hit = s_api.res_seq == seq && s_api.res[0];
        s_api.busy = !hit; // a late answer of an earlier call: keep waiting for ours
        cJSON *r = hit ? cJSON_Parse(s_api.res) : NULL;
        zb_core_unlock();
        if (hit) {
            if (r && out)
                *out = r;
            else
                cJSON_Delete(r);
            return r ? ESP_OK : ESP_ERR_NO_MEM;
        }
    }
    zb_core_lock();
    s_api.busy = false;
    zb_core_unlock();
    return e == ESP_OK ? ESP_ERR_TIMEOUT : e;
}

// ------------------------------------------------------------ JSON for the web
static cJSON *group_obj(group_t *g)
{
    char id[ZB_GROUP_ID_STR_MAX];
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "id", g->id);
    zb_group_id_str(g->dev->ieee, id);
    cJSON_AddStringToObject(o, "gid", id);
    cJSON_AddStringToObject(o, "name", g->name[0] ? g->name : id);
    cJSON_AddBoolToObject(o, "online", !g->dev->offline);
    cJSON_AddNumberToObject(o, "lqi", g->dev->lqi);
    cJSON *m = cJSON_AddArrayToObject(o, "members");
    zb_group_member_t ms[64];
    int n = zb_group_members(g->id, ms, 64);
    for (int i = 0; i < n; i++) {
        cJSON *x = cJSON_CreateObject();
        char s[17];
        zb_ieee_str(ms[i].d->ieee, s);
        cJSON_AddStringToObject(x, "ieee", s);
        cJSON_AddNumberToObject(x, "ep", ms[i].ep);
        cJSON_AddStringToObject(x, "name", ms[i].d->name);
        cJSON_AddBoolToObject(x, "online", ms[i].d->active && !ms[i].d->offline);
        cJSON_AddItemToArray(m, x);
    }
    return o;
}

cJSON *zb_group_dev_json(const zb_device_t *g)
{
    group_t *gr = zb_is_group(g->ieee) ? find(zb_group_of(g->ieee)) : NULL;
    if (!gr)
        return NULL;
    cJSON *o = group_obj(gr);
    cJSON_AddItemToObject(o, "exposes", zb_expose_json(g));
    if (g->state)
        cJSON_AddItemToObject(o, "state", cJSON_Duplicate(g->state, true));
    return o;
}

cJSON *zb_group_json(uint16_t id)
{
    zb_core_lock();
    group_t *g = find(id);
    cJSON *o = g ? zb_group_dev_json(g->dev) : NULL;
    zb_core_unlock();
    return o;
}

cJSON *zb_groups_json(void)
{
    cJSON *a = cJSON_CreateArray();
    zb_core_lock();
    for (int i = 0; i < s_n && a; i++)
        cJSON_AddItemToArray(a, zb_group_dev_json(s_g[i]->dev));
    zb_core_unlock();
    cJSON *r = cJSON_CreateObject();
    cJSON_AddItemToObject(r, "groups", a);
    return r;
}

const zb_device_t *zb_group_dev(uint64_t ieee)
{
    group_t *g = zb_is_group(ieee) ? find(zb_group_of(ieee)) : NULL;
    return g ? g->dev : NULL;
}

int zb_group_count(void) { return s_n; }
const zb_device_t *zb_group_at(int i) { return i >= 0 && i < s_n ? s_g[i]->dev : NULL; }

// ------------------------------------------------------------ start
void zb_groups_init(void)
{
    if (!s_api.done)
        s_api.done = zb_sem_new();
    load();
    for (int i = 0; i < s_n; i++) {
        s_g[i]->dev = zb_calloc(1, sizeof(zb_device_t));
        if (s_g[i]->dev)
            rebuild(s_g[i]);
    }
}
