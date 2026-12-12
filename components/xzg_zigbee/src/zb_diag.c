// Diagnostics and network map (stage 4): Mgmt_Lqi_req / Mgmt_Bind_req walks, ZDO bind/unbind, ZCL read/configure
// reporting. All requests are sequential (one outstanding ZDO request at a time) and run in the zb_core task.
// Results are cached in RAM (PSRAM via cJSON) and served by the REST API (/api/zigbee/map, /api/zigbee/diag).
#include <stdio.h>
#include <string.h>
#include "xzg_zigbee.h"
#include "zb_core.h"
#include "zb_lib.h"
#include "zb_zclf.h"
#include "../core/zb_core_int.h"
#include "../core/zb_port.h"
#include "zb_attrs.h"

static const char *TAG = "zb_diag";
#define REQ_TIMEOUT_MS 4000
#define QMAX 64

typedef struct { uint16_t nwk; uint16_t cluster; uint8_t start; uint8_t tries; } req_t; // 0x0031 lqi / 0x0033 bind
static struct {
    req_t q[QMAX];
    int qn;
    bool busy;       // q[0] sent, waiting
    uint32_t due;
    cJSON *nb;       // {"<nwk hex>": [neighbor...]} (map, keyed by the table owner)
    cJSON *binds;    // {"<ieee>": [bind...]}
    cJSON *rep;      // {"<ieee>": [report cfg...]}
    cJSON *attrs;    // {"<ieee>": [attribute read status...]} (zb_attrs.h)
    cJSON *ts;       // {"map": unix, "<ieee>.binds": unix, ...}
    uint32_t map_ts;
    uint8_t rep_tsn;
} D;

static void ensure(void)
{
    if (!D.nb) {
        D.nb = cJSON_CreateObject();
        D.binds = cJSON_CreateObject();
        D.rep = cJSON_CreateObject();
        D.ts = cJSON_CreateObject();
        D.attrs = cJSON_CreateObject();
    }
}

static void q_push(uint16_t nwk, uint16_t cluster, uint8_t start)
{
    for (int i = 0; i < D.qn; i++)
        if (D.q[i].nwk == nwk && D.q[i].cluster == cluster && D.q[i].start == start)
            return;
    if (D.qn < QMAX)
        D.q[D.qn++] = (req_t){nwk, cluster, start, 0};
}

static void q_pop(void)
{
    if (D.qn)
        memmove(D.q, D.q + 1, (--D.qn) * sizeof(req_t));
    D.busy = false;
}

static void send_head(void)
{
    req_t *r = &D.q[0];
    uint8_t b = r->start;
    esp_err_t e = zb_core_adapter()->send_zdo(r->nwk, r->cluster, &b, 1);
    ZB_LOGI(TAG, "%04x mgmt %s start %u (try %u): %s", r->nwk, r->cluster == 0x0031 ? "lqi" : "bind", r->start, r->tries + 1, esp_err_to_name(e));
    D.busy = true;
    D.due = zb_ms() + REQ_TIMEOUT_MS;
}

void zb_diag_tick(void)
{
    if (D.busy && (int32_t)(zb_ms() - D.due) >= 0) {
        if (++D.q[0].tries >= 2) {
            ZB_LOGW(TAG, "%04x mgmt %04x: no answer", D.q[0].nwk, D.q[0].cluster);
            q_pop();
        } else
            D.busy = false;
    }
    if (!D.busy && D.qn)
        send_head();
}

static void ts_set(const char *k)
{
    cJSON_DeleteItemFromObject(D.ts, k);
    cJSON_AddNumberToObject(D.ts, k, zb_unix());
}

static const char *const REL[] = {"parent", "child", "sibling", "none", "previousChild"};
static const char *const DT[] = {"coordinator", "router", "end", "unknown"};

void zb_hook_zdo_rx(zb_device_t *d, const zb_evt_t *e)
{
    if ((e->cluster != 0x8031 && e->cluster != 0x8033) || e->len < 4)
        return;
    ensure();
    const uint8_t *p = e->data;
    uint8_t st = p[0], total = p[1], start = p[2], cnt = p[3];
    bool head = D.busy && D.q[0].nwk == e->nwk && D.q[0].cluster == (e->cluster & 0x7FFF);
    if (head)
        q_pop();
    if (st) {
        ZB_LOGW(TAG, "%04x mgmt %04x status 0x%02x", e->nwk, e->cluster, st);
        return;
    }
    char key[17];
    if (e->cluster == 0x8031) {
        snprintf(key, sizeof(key), "%04x", e->nwk);
        cJSON *arr = cJSON_GetObjectItem(D.nb, key);
        if (!arr || !start) {
            cJSON_DeleteItemFromObject(D.nb, key);
            arr = cJSON_AddArrayToObject(D.nb, key);
        }
        const uint8_t *x = p + 4;
        for (int i = 0; i < cnt && x + 22 <= p + e->len; i++, x += 22) {
            uint64_t ieee = 0;
            for (int k = 7; k >= 0; k--)
                ieee = (ieee << 8) | x[8 + k];
            uint16_t nwk = x[16] | (x[17] << 8);
            uint8_t bf = x[18];
            cJSON *n = cJSON_CreateObject();
            char s[17];
            zb_ieee_str(ieee, s);
            cJSON_AddStringToObject(n, "ieee", s);
            snprintf(s, sizeof(s), "%04x", nwk);
            cJSON_AddStringToObject(n, "nwk", s);
            cJSON_AddStringToObject(n, "type", DT[bf & 3]);
            cJSON_AddStringToObject(n, "rel", REL[((bf >> 4) & 7) < 5 ? (bf >> 4) & 7 : 3]);
            cJSON_AddNumberToObject(n, "depth", x[20]);
            cJSON_AddNumberToObject(n, "lqi", x[21]);
            cJSON_AddItemToArray(arr, n);
            // walk routers we did not ask yet (map refresh)
            if ((bf & 3) <= 1 && nwk != 0x0000 && D.map_ts && !cJSON_GetObjectItem(D.nb, s))
                q_push(nwk, 0x0031, 0);
        }
        if (start + cnt < total && cnt)
            q_push(e->nwk, 0x0031, start + cnt);
        ZB_LOGI(TAG, "%04x lqi table %u..%u of %u", e->nwk, start, start + cnt, total);
        if (!D.qn)
            D.map_ts = 0, ts_set("map");
    } else {
        if (!d)
            return;
        zb_ieee_str(d->ieee, key);
        cJSON *arr = cJSON_GetObjectItem(D.binds, key);
        if (!arr || !start) {
            cJSON_DeleteItemFromObject(D.binds, key);
            arr = cJSON_AddArrayToObject(D.binds, key);
        }
        const uint8_t *x = p + 4, *end = p + e->len;
        for (int i = 0; i < cnt && x + 12 <= end; i++) {
            cJSON *b = cJSON_CreateObject();
            cJSON_AddNumberToObject(b, "ep", x[8]);
            cJSON_AddNumberToObject(b, "cluster", x[9] | (x[10] << 8));
            uint8_t mode = x[11];
            char s[17];
            if (mode == 3 && x + 21 <= end) {
                uint64_t ieee = 0;
                for (int k = 7; k >= 0; k--)
                    ieee = (ieee << 8) | x[12 + k];
                zb_ieee_str(ieee, s);
                cJSON_AddStringToObject(b, "dst", s);
                cJSON_AddNumberToObject(b, "dstEp", x[20]);
                x += 21;
            } else if (mode == 1 && x + 14 <= end) {
                cJSON_AddNumberToObject(b, "group", x[12] | (x[13] << 8));
                x += 14;
            } else {
                cJSON_Delete(b);
                break;
            }
            cJSON_AddItemToArray(arr, b);
        }
        if (start + cnt < total && cnt)
            q_push(e->nwk, 0x0033, start + cnt);
        char tk[32];
        snprintf(tk, sizeof(tk), "%s.binds", key);
        ts_set(tk);
        ZB_LOGI(TAG, "%s bind table %u..%u of %u", d->name, start, start + cnt, total);
    }
}

// ---------------------------------------------------------------- reporting: read config of the known attributes
static void rep_store(zb_device_t *d, uint8_t ep, uint16_t cl, uint16_t attr, int status, int type, int min, int max, int ch, const char *src)
{
    char key[17];
    zb_ieee_str(d->ieee, key);
    cJSON *arr = cJSON_GetObjectItem(D.rep, key);
    if (!arr)
        arr = cJSON_AddArrayToObject(D.rep, key);
    cJSON *it, *r = NULL;
    cJSON_ArrayForEach(it, arr)
    if (cJSON_GetObjectItem(it, "ep")->valueint == ep && cJSON_GetObjectItem(it, "cluster")->valueint == cl &&
        cJSON_GetObjectItem(it, "attr")->valueint == attr) r = it;
    if (!r) {
        r = cJSON_CreateObject();
        cJSON_AddNumberToObject(r, "ep", ep);
        cJSON_AddNumberToObject(r, "cluster", cl);
        cJSON_AddNumberToObject(r, "attr", attr);
        cJSON_AddItemToArray(arr, r);
    }
#define SETN(k, v) do { cJSON_DeleteItemFromObject(r, k); cJSON_AddNumberToObject(r, k, v); } while (0)
    SETN("status", status);
    if (!status) {
        SETN("type", type);
        SETN("min", min);
        SETN("max", max);
        SETN("change", ch);
    }
    cJSON_DeleteItemFromObject(r, "src");
    cJSON_AddStringToObject(r, "src", src);
}

static void read_reporting(zb_device_t *d)
{
    const zb_desc_t *ds = (const zb_desc_t *)d->desc;
    // attribute list: description reportings, else On/Off + measured values of the in-clusters
    struct { uint8_t ep; uint16_t c, a; } l[24];
    int n = 0;
    if (ds)
        for (uint16_t i = 0; i < ds->n_rep && n < 24; i++)
            l[n++] = (typeof(l[0])){ds->rep[i].ep, ds->rep[i].c, ds->rep[i].a};
    else
        for (int k = 0; k < d->n_ep; k++)
            for (int j = 0; j < d->ep[k].n_in && n < 24; j++) {
                uint16_t c = d->ep[k].in[j];
                if (c == 0x0006 || c == 0x0008 || c == 0x0402 || c == 0x0405 || c == 0x0001 || c == 0x0702 || c == 0x0B04)
                    l[n++] = (typeof(l[0])){d->ep[k].ep, c, c == 0x0001 ? 0x0021 : c == 0x0B04 ? 0x050B : 0};
            }
    for (int i = 0; i < n; i++) { // one request per cluster: all its attributes
        bool first = true;
        for (int k = 0; k < i; k++)
            if (l[k].ep == l[i].ep && l[k].c == l[i].c)
                first = false;
        if (!first)
            continue;
        uint8_t z[64], *p = z;
        *p++ = 0x00;
        *p++ = zb_core_tsn();
        *p++ = 0x08; // read reporting configuration
        for (int k = i; k < n && p + 3 <= z + sizeof(z); k++)
            if (l[k].ep == l[i].ep && l[k].c == l[i].c) {
                *p++ = 0x00;
                *p++ = l[k].a;
                *p++ = l[k].a >> 8;
                rep_store(d, l[k].ep, l[k].c, l[k].a, -1, 0, 0, 0, 0, "pending");
            }
        esp_err_t e = zb_core_send_zcl(d, l[i].ep, l[i].c, z, p - z);
        ZB_LOGI(TAG, "%s read reporting ep %u %04x: %s", d->name, l[i].ep, l[i].c, esp_err_to_name(e));
    }
}

// ---------------------------------------------------------------- attribute read status (homed: read after interview)
#define ATTR_TIMEOUT_MS 10000
static cJSON *attrs_arr(zb_device_t *d)
{
    char key[17];
    zb_ieee_str(d->ieee, key);
    cJSON *arr = cJSON_GetObjectItem(D.attrs, key);
    return arr ? arr : cJSON_AddArrayToObject(D.attrs, key);
}

// Read the known attributes (zb_attrs_known + description reportings) of the in-clusters; ep/cluster 0 = all.
void zb_diag_read_attrs(zb_device_t *d, uint8_t only_ep, uint16_t only_cl)
{
    ensure();
    cJSON *arr = attrs_arr(d);
    const zb_desc_t *ds = (const zb_desc_t *)d->desc;
    for (int k = 0; k < d->n_ep; k++) {
        if (d->ep[k].profile != 0x0104 || (only_ep && d->ep[k].ep != only_ep))
            continue;
        for (int j = 0; j < d->ep[k].n_in; j++) {
            uint16_t c = d->ep[k].in[j], ids[24];
            if (only_cl && c != only_cl)
                continue;
            int n = zb_attrs_known(c, ids, 24);
            for (uint16_t i = 0; ds && i < ds->n_rep && n < 24; i++) {
                bool dup = ds->rep[i].ep != d->ep[k].ep || ds->rep[i].c != c;
                for (int m = 0; m < n && !dup; m++)
                    dup = ids[m] == ds->rep[i].a;
                if (!dup)
                    ids[n++] = ds->rep[i].a;
            }
            for (int i = 0; i < n; i += 8) { // homed sends one request per property; small batches keep frames short
                int m = n - i < 8 ? n - i : 8;
                uint8_t z[24];
                size_t len = zclf_build_read(z, sizeof(z), zb_core_tsn(), 0, ids + i, m);
                for (int q = 0; q < m; q++)
                    zb_attrs_pending(arr, d->ep[k].ep, c, ids[i + q], zb_ms());
                esp_err_t e = zb_core_send_zcl(d, d->ep[k].ep, c, z, len);
                ZB_LOGI(TAG, "%s read attrs ep %u %04x (%d): %s", d->name, d->ep[k].ep, c, m, esp_err_to_name(e));
            }
        }
    }
}

bool zb_diag_on_zcl(zb_device_t *d, const zb_evt_t *e)
{
    zcl_hdr_t h;
    if (!zcl_parse_hdr(e->data, e->len, &h) || (h.fc & ZCL_FC_CLUSTER))
        return false;
    ensure();
    if (h.cmd == ZCL_CMD_READ_ATTR_RSP || h.cmd == ZCL_CMD_REPORT_ATTR) {
        // values are also handled by the property handlers: never consume
        zb_attrs_apply(attrs_arr(d), e->src_ep, e->cluster, h.cmd, e->data + h.hdr_len, e->len - h.hdr_len, zb_unix());
        return false;
    }
    if (h.cmd != 0x09)
        return false;
    const uint8_t *p = e->data + h.hdr_len, *end = e->data + e->len;
    while (p + 4 <= end) {
        uint8_t st = p[0], dir = p[1];
        uint16_t attr = p[2] | (p[3] << 8);
        p += 4;
        if (st || dir) {
            rep_store(d, e->src_ep, e->cluster, attr, st ? st : 0xFF, 0, 0, 0, 0, "device");
            if (dir)
                p += 2; // timeout
            continue;
        }
        if (p + 5 > end)
            break;
        uint8_t type = p[0];
        uint16_t mn = p[1] | (p[2] << 8), mx = p[3] | (p[4] << 8);
        p += 5;
        int vs = zclf_value_size(type, NULL, 8), ch = 0;
        bool analog = (type >= 0x20 && type <= 0x2F) || (type >= 0x38 && type <= 0x3A) || (type >= 0xE0 && type <= 0xE2);
        if (analog && vs > 0 && p + vs <= end) {
            for (int k = vs - 1; k >= 0; k--)
                ch = (ch << 8) | p[k];
            p += vs;
        }
        rep_store(d, e->src_ep, e->cluster, attr, 0, type, mn, mx, ch, "device");
    }
    char tk[32], key[17];
    zb_ieee_str(d->ieee, key);
    snprintf(tk, sizeof(tk), "%s.reporting", key);
    ts_set(tk);
    return true;
}

// ---------------------------------------------------------------- commands (from REST via ZB_CMD_GLUE)
void zb_diag_cmd(const cJSON *j)
{
    ensure();
    const char *op = cJSON_GetStringValue(cJSON_GetObjectItem(j, "op"));
    uint64_t ieee = 0;
    const char *is = cJSON_GetStringValue(cJSON_GetObjectItem(j, "ieee"));
    if (is)
        zb_ieee_parse(is, &ieee);
    zb_device_t *d = ieee ? zb_dev_find(ieee) : NULL;
    if (!op)
        return;
    if (!strcmp(op, "map")) {
        cJSON_Delete(D.nb);
        D.nb = cJSON_CreateObject();
        D.map_ts = zb_ms();
        q_push(0x0000, 0x0031, 0);
        for (int i = 0; i < zb_dev_count(); i++) // known routers too (in case the coordinator table misses them)
            if (zb_dev_at(i)->logical_type == 1 && zb_dev_at(i)->interview == ZB_IV_DONE)
                q_push(zb_dev_at(i)->nwk, 0x0031, 0);
        return;
    }
    if (!d)
        return;
    if (!strcmp(op, "binds"))
        q_push(d->nwk, 0x0033, 0);
    else if (!strcmp(op, "reporting"))
        read_reporting(d);
    else if (!strcmp(op, "attrs"))
        zb_diag_read_attrs(d, (uint8_t)cJSON_GetNumberValue(cJSON_GetObjectItem(j, "ep")) * cJSON_IsNumber(cJSON_GetObjectItem(j, "ep")),
                           (uint16_t)(cJSON_IsNumber(cJSON_GetObjectItem(j, "cluster")) ? cJSON_GetNumberValue(cJSON_GetObjectItem(j, "cluster")) : 0));
    else if (!strcmp(op, "bind") || !strcmp(op, "unbind")) {
        int ep = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "ep")), cl = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "cluster"));
        const cJSON *dst = cJSON_GetObjectItem(j, "dst"), *grp = cJSON_GetObjectItem(j, "group");
        uint8_t b[32];
        uint16_t n;
        if (cJSON_IsNumber(grp)) {
            uint8_t *p = b;
            for (int k = 0; k < 8; k++)
                *p++ = d->ieee >> (8 * k);
            *p++ = ep;
            *p++ = cl;
            *p++ = cl >> 8;
            *p++ = 1;
            *p++ = grp->valueint;
            *p++ = grp->valueint >> 8;
            n = p - b;
        } else {
            uint64_t di = 0;
            zb_adapter_info_t in;
            if (cJSON_IsString(dst))
                zb_ieee_parse(dst->valuestring, &di);
            if (!di && zb_core_adapter()->get_info(&in) == ESP_OK)
                di = in.ieee; // default: coordinator
            const cJSON *dep = cJSON_GetObjectItem(j, "dstEp");
            n = zdo_build_bind(b, d->ieee, ep, cl, di, cJSON_IsNumber(dep) ? dep->valueint : 1);
        }
        esp_err_t e = zb_core_adapter()->send_zdo(d->nwk, op[0] == 'b' ? 0x0021 : 0x0022, b, n);
        ZB_LOGI(TAG, "%s %s ep %d cluster %04x: %s", d->name, op, ep, cl, esp_err_to_name(e));
        q_push(d->nwk, 0x0033, 0); // re-read the table afterwards
    } else if (!strcmp(op, "report")) {
        int ep = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "ep")), cl = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "cluster"));
        int at = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "attr")), ty = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "type"));
        int mn = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "min")), mx = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "max"));
        int ch = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "change"));
        uint8_t z[24], *p = z;
        *p++ = 0x00;
        *p++ = zb_core_tsn();
        *p++ = 0x06;
        *p++ = 0x00;
        *p++ = at;
        *p++ = at >> 8;
        *p++ = ty;
        *p++ = mn;
        *p++ = mn >> 8;
        *p++ = mx;
        *p++ = mx >> 8;
        int vs = zclf_value_size(ty, NULL, 8);
        bool analog = (ty >= 0x20 && ty <= 0x2F) || (ty >= 0x38 && ty <= 0x3A) || (ty >= 0xE0 && ty <= 0xE2);
        for (int k = 0; analog && vs > 0 && k < vs && k < 8; k++)
            *p++ = k < 4 ? (uint8_t)((uint32_t)ch >> (8 * k)) : 0;
        esp_err_t e = zb_core_send_zcl(d, ep, cl, z, p - z);
        ZB_LOGI(TAG, "%s configure reporting ep %d %04x/%04x min %d max %d ch %d: %s", d->name, ep, cl, at, mn, mx, ch, esp_err_to_name(e));
        rep_store(d, ep, cl, at, -1, ty, mn, mx, ch, "pending");
    }
}

// ---------------------------------------------------------------- JSON for REST
static cJSON *dup_or(cJSON *o, const char *k, bool arr)
{
    cJSON *x = o ? cJSON_GetObjectItem(o, k) : NULL;
    return x ? cJSON_Duplicate(x, 1) : arr ? cJSON_CreateArray() : cJSON_CreateObject();
}

cJSON *zb_diag_device_json(uint64_t ieee)
{
    char key[17], tk[32];
    zb_ieee_str(ieee, key);
    zb_core_lock();
    zb_device_t *d = zb_dev_find(ieee);
    cJSON *j = cJSON_CreateObject();
    cJSON_AddItemToObject(j, "binds", dup_or(D.binds, key, true));
    cJSON_AddItemToObject(j, "reporting", dup_or(D.rep, key, true));
    cJSON *aa = D.attrs ? cJSON_GetObjectItem(D.attrs, key) : NULL;
    if (aa)
        zb_attrs_expire(aa, zb_ms(), ATTR_TIMEOUT_MS);
    cJSON_AddItemToObject(j, "attrs", dup_or(D.attrs, key, true));
    char nk[5];
    snprintf(nk, sizeof(nk), "%04x", d ? d->nwk : 0xFFFF);
    cJSON_AddItemToObject(j, "neighbors", dup_or(D.nb, nk, true));
    cJSON *ts = cJSON_AddObjectToObject(j, "ts");
    const char *ks[] = {"binds", "reporting"};
    for (int i = 0; i < 2; i++) {
        snprintf(tk, sizeof(tk), "%s.%s", key, ks[i]);
        cJSON *t = D.ts ? cJSON_GetObjectItem(D.ts, tk) : NULL;
        cJSON_AddNumberToObject(ts, ks[i], t ? t->valuedouble : 0);
    }
    // description reportings/bindings (what the firmware configured), for comparison in the UI
    const zb_desc_t *ds = d ? (const zb_desc_t *)d->desc : NULL;
    cJSON *lb = cJSON_AddArrayToObject(j, "libBinds"), *lr = cJSON_AddArrayToObject(j, "libReporting");
    for (uint16_t i = 0; ds && i < ds->n_bind; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "ep", ds->bind[i].ep);
        cJSON_AddNumberToObject(o, "cluster", ds->bind[i].c);
        cJSON_AddItemToArray(lb, o);
    }
    for (uint16_t i = 0; ds && i < ds->n_rep; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "ep", ds->rep[i].ep);
        cJSON_AddNumberToObject(o, "cluster", ds->rep[i].c);
        cJSON_AddNumberToObject(o, "attr", ds->rep[i].a);
        cJSON_AddNumberToObject(o, "type", ds->rep[i].t);
        cJSON_AddNumberToObject(o, "min", ds->rep[i].min);
        cJSON_AddNumberToObject(o, "max", ds->rep[i].max);
        cJSON_AddNumberToObject(o, "change", ds->rep[i].ch);
        cJSON_AddItemToArray(lr, o);
    }
    cJSON_AddBoolToObject(j, "busy", D.qn > 0);
    zb_core_unlock();
    return j;
}

cJSON *zb_diag_map_json(void)
{
    zb_core_lock();
    cJSON *j = cJSON_CreateObject();
    cJSON *t = D.ts ? cJSON_GetObjectItem(D.ts, "map") : NULL;
    cJSON_AddNumberToObject(j, "ts", t ? t->valuedouble : 0);
    cJSON_AddBoolToObject(j, "busy", D.map_ts != 0 && D.qn > 0);
    cJSON *nodes = cJSON_AddArrayToObject(j, "nodes"), *links = cJSON_AddArrayToObject(j, "links");
    zb_adapter_info_t in = {0};
    if (zb_core_adapter())
        zb_core_adapter()->get_info(&in);
    char s[17];
    cJSON *n = cJSON_CreateObject();
    zb_ieee_str(in.ieee, s);
    cJSON_AddStringToObject(n, "ieee", s);
    cJSON_AddStringToObject(n, "nwk", "0000");
    cJSON_AddStringToObject(n, "type", "coordinator");
    cJSON_AddStringToObject(n, "name", "Coordinator");
    cJSON_AddItemToArray(nodes, n);
    for (int i = 0; i < zb_dev_count(); i++) {
        zb_device_t *d = zb_dev_at(i);
        if (d->removed)
            continue;
        n = cJSON_CreateObject();
        zb_ieee_str(d->ieee, s);
        cJSON_AddStringToObject(n, "ieee", s);
        snprintf(s, sizeof(s), "%04x", d->nwk);
        cJSON_AddStringToObject(n, "nwk", s);
        cJSON_AddStringToObject(n, "type", d->logical_type == 1 ? "router" : d->logical_type == 0 ? "coordinator" : "end");
        cJSON_AddStringToObject(n, "name", d->name);
        cJSON_AddBoolToObject(n, "online", !d->offline);
        cJSON_AddItemToArray(nodes, n);
    }
    // links: neighbor tables (owner nwk -> neighbor ieee), plus binds
    cJSON *own;
    if (D.nb)
        cJSON_ArrayForEach(own, D.nb)
        {
            cJSON *nb;
            cJSON_ArrayForEach(nb, own)
            {
                cJSON *l = cJSON_CreateObject();
                cJSON_AddStringToObject(l, "from", own->string);
                cJSON_AddStringToObject(l, "to", cJSON_GetStringValue(cJSON_GetObjectItem(nb, "nwk")));
                cJSON_AddStringToObject(l, "toIeee", cJSON_GetStringValue(cJSON_GetObjectItem(nb, "ieee")));
                cJSON_AddNumberToObject(l, "lqi", cJSON_GetNumberValue(cJSON_GetObjectItem(nb, "lqi")));
                cJSON_AddStringToObject(l, "rel", cJSON_GetStringValue(cJSON_GetObjectItem(nb, "rel")));
                cJSON_AddStringToObject(l, "toType", cJSON_GetStringValue(cJSON_GetObjectItem(nb, "type")));
                cJSON_AddStringToObject(l, "kind", "lqi");
                cJSON_AddItemToArray(links, l);
            }
        }
    if (D.binds)
        cJSON_ArrayForEach(own, D.binds)
        {
            uint64_t ie = 0;
            zb_ieee_parse(own->string, &ie);
            zb_device_t *d = zb_dev_find(ie);
            cJSON *b;
            cJSON_ArrayForEach(b, own)
            {
                const char *dst = cJSON_GetStringValue(cJSON_GetObjectItem(b, "dst"));
                if (!d || !dst)
                    continue;
                uint64_t di = 0;
                zb_ieee_parse(dst, &di);
                zb_device_t *t = zb_dev_find(di);
                cJSON *l = cJSON_CreateObject();
                snprintf(s, sizeof(s), "%04x", d->nwk);
                cJSON_AddStringToObject(l, "from", s);
                snprintf(s, sizeof(s), "%04x", t ? t->nwk : 0);
                cJSON_AddStringToObject(l, "to", s);
                cJSON_AddNumberToObject(l, "cluster", cJSON_GetNumberValue(cJSON_GetObjectItem(b, "cluster")));
                cJSON_AddStringToObject(l, "kind", "bind");
                cJSON_AddItemToArray(links, l);
            }
        }
    zb_core_unlock();
    return j;
}
