// Device interview: node descriptor -> active endpoints -> simple descriptors -> Basic (manufacturer/model/power/fw)
// -> library request -> DONE. Runs in the zb_core task. Bind/report (BIND_REPORT) follows in stage 2 (handlers/library).
#include <stdio.h>
#include <string.h>
#include "zb_power.h"
#include "zb_core_int.h"
#include "zb_lib.h"
#include "zb_zclf.h"

static const char *TAG = "zb_iv";
esp_err_t zb_lib_request(uint32_t hash, const char *manuf, const char *model) __attribute__((weak)); // line B, optional
#define IV_MAX 8
#define IV_TIMEOUT_MS 4000
#define IV_RETRIES 4

typedef struct {
    zb_device_t *d;
    uint8_t eps[32], n_eps, ep_idx, basic_ep;
    uint8_t retries, basic_tsn;
    uint32_t deadline;
} iv_ctx_t;
static iv_ctx_t s_iv[IV_MAX];

const char *zb_iv_name(uint8_t iv)
{
    static const char *n[] = {"new", "nodeDesc", "activeEp", "simpleDesc", "basic", "library", "bindReport", "done", "failed"};
    return iv <= ZB_IV_FAILED ? n[iv] : "?";
}

static iv_ctx_t *ctx_of(const zb_device_t *d)
{
    for (int i = 0; i < IV_MAX; i++)
        if (s_iv[i].d == d)
            return &s_iv[i];
    return NULL;
}

void zb_iv_forget(zb_device_t *d)
{
    iv_ctx_t *c = ctx_of(d);
    if (c)
        memset(c, 0, sizeof(*c));
}

static void send_step(iv_ctx_t *c)
{
    zb_device_t *d = c->d;
    const zb_adapter_ops_t *a = zb_core_adapter();
    uint8_t b[16];
    esp_err_t e = ESP_FAIL;
    c->deadline = zb_ms() + IV_TIMEOUT_MS * (c->retries + 1);
    switch (d->interview) {
    case ZB_IV_NODE_DESC:
        e = a->send_zdo(d->nwk, 0x0002, b, zdo_build_nwk(b, d->nwk));
        break;
    case ZB_IV_ACTIVE_EP:
        e = a->send_zdo(d->nwk, 0x0005, b, zdo_build_nwk(b, d->nwk));
        break;
    case ZB_IV_SIMPLE_DESC:
        e = a->send_zdo(d->nwk, 0x0004, b, zdo_build_simple(b, d->nwk, c->eps[c->ep_idx]));
        break;
    case ZB_IV_BASIC: {
        static const uint16_t ids[] = {ZCL_BASIC_MANUF, ZCL_BASIC_MODEL, ZCL_BASIC_POWER, ZCL_BASIC_SW_BUILD};
        uint8_t z[16];
        c->basic_tsn = zb_core_tsn();
        // some devices (Xiaomi) reject long reads: after 2 failures ask only for the model
        size_t n = zclf_build_read(z, sizeof(z), c->basic_tsn, 0, ids, c->retries >= 2 ? 2 : 4);
        e = zb_core_send_zcl(d, c->basic_ep, ZCL_CLUSTER_BASIC, z, n);
        break;
    }
    default:
        return;
    }
    ZB_LOGI(TAG, "%04x %s (try %u): %s", d->nwk, zb_iv_name(d->interview), c->retries + 1, e == ESP_OK ? "sent" : "send failed");
}

static void set_state(iv_ctx_t *c, uint8_t st)
{
    c->d->interview = st;
    c->retries = 0;
    send_step(c);
}

static void finish(iv_ctx_t *c, bool ok)
{
    // homed interviewTimeoutHandler: LUMI devices that only report modelName are battery powered
    if (!c->d->power_source && !strncmp(c->d->model, "lumi", 4))
        c->d->power_source = ZB_PS_BATTERY;
    zb_device_t *d = c->d;
    char s[17];
    zb_ieee_str(d->ieee, s);
    if (ok) {
        d->lib_hash = zb_lib_hash(d->manuf, d->model);
        d->lib_state = ZB_LIB_GENERIC;
        if (zb_lib_request && zb_lib_request(d->lib_hash, d->manuf, d->model) == ESP_OK)
            d->lib_state = ZB_LIB_PENDING;
        d->interview = ZB_IV_DONE;
        if (!d->name[0])
            snprintf(d->name, sizeof(d->name), "%s", d->model[0] ? d->model : s);
        ZB_LOGI(TAG, "%s interview done: \"%s\" / \"%s\" fw \"%s\" eps %u lib %08lx", s, d->manuf, d->model, d->fw, d->n_ep,
                (unsigned long)d->lib_hash);
    } else {
        d->interview = ZB_IV_FAILED;
        ZB_LOGW(TAG, "%s interview failed", s);
    }
    zb_core_save(d);
    memset(c, 0, sizeof(*c));
    zb_core_notify(d, ok ? "interviewFinished" : "interviewFailed");
}

void zb_iv_start(zb_device_t *d)
{
    iv_ctx_t *c = ctx_of(d);
    if (!c)
        for (int i = 0; i < IV_MAX && !c; i++)
            if (!s_iv[i].d)
                c = &s_iv[i];
    if (!c) {
        ZB_LOGW(TAG, "too many interviews, %04x deferred", d->nwk);
        d->interview = ZB_IV_NEW; // retried by the core tick
        return;
    }
    memset(c, 0, sizeof(*c));
    c->d = d;
    set_state(c, ZB_IV_NODE_DESC);
}

static bool has_in(const zb_endpoint_t *e, uint16_t cl)
{
    for (int i = 0; i < e->n_in; i++)
        if (e->in[i] == cl)
            return true;
    return false;
}

static void after_eps(iv_ctx_t *c)
{
    zb_device_t *d = c->d;
    c->basic_ep = d->n_ep ? d->ep[0].ep : 1;
    for (int i = 0; i < d->n_ep; i++)
        if (d->ep[i].profile != 0xA1E0 && has_in(&d->ep[i], ZCL_CLUSTER_BASIC)) {
            c->basic_ep = d->ep[i].ep;
            break;
        }
    set_state(c, ZB_IV_BASIC);
}

void zb_iv_on_zdo(zb_device_t *d, const zb_evt_t *e)
{
    iv_ctx_t *c = ctx_of(d);
    if (!c)
        return;
    switch (e->cluster) {
    case 0x8002: {
        zdo_node_desc_t nd;
        if (d->interview != ZB_IV_NODE_DESC || !zdo_parse_node_desc(e->data, e->len, &nd) || nd.status)
            return;
        d->logical_type = nd.logical_type;
        d->manuf_code = nd.manuf;
        d->rx_on_idle = nd.mac_cap & 0x08;
        set_state(c, ZB_IV_ACTIVE_EP);
        break;
    }
    case 0x8005: {
        zdo_active_ep_t ae;
        if (d->interview != ZB_IV_ACTIVE_EP || !zdo_parse_active_ep(e->data, e->len, &ae) || ae.status)
            return;
        memcpy(c->eps, ae.ep, ae.n);
        c->n_eps = ae.n;
        c->ep_idx = 0;
        zb_dev_free_eps(d);
        if (!ae.n) {
            after_eps(c);
            return;
        }
        set_state(c, ZB_IV_SIMPLE_DESC);
        break;
    }
    case 0x8004: {
        zdo_simple_t sd;
        if (d->interview != ZB_IV_SIMPLE_DESC || !zdo_parse_simple(e->data, e->len, &sd))
            return;
        if (!sd.status && sd.ep == c->eps[c->ep_idx])
            zb_dev_set_ep(d, sd.ep, sd.profile, sd.dev_id, sd.in, sd.n_in, sd.out, sd.n_out);
        else if (sd.status || sd.ep != c->eps[c->ep_idx])
            return; // wait for retry
        if (++c->ep_idx >= c->n_eps)
            after_eps(c);
        else {
            c->retries = 0;
            send_step(c);
        }
        break;
    }
    default:
        break;
    }
}

static void on_basic_attr(const zcl_attr_t *a, void *arg)
{
    zb_device_t *d = arg;
    int64_t v;
    if (a->status)
        return;
    switch (a->id) {
    case ZCL_BASIC_MANUF: zcl_attr_str(a, d->manuf, sizeof(d->manuf)); break;
    case ZCL_BASIC_MODEL: zcl_attr_str(a, d->model, sizeof(d->model)); break;
    case ZCL_BASIC_SW_BUILD: zcl_attr_str(a, d->fw, sizeof(d->fw)); break;
    case ZCL_BASIC_POWER:
        // homed zigbee.cpp: 8-bit unsigned/enum value stored raw (bit7 = battery backup)
        if ((a->type == 0x20 || a->type == 0x30) && zcl_attr_int(a, &v))
            d->power_source = (uint8_t)v;
        break;
    default: break;
    }
}

bool zb_iv_on_zcl(zb_device_t *d, const zb_evt_t *e)
{
    iv_ctx_t *c = ctx_of(d);
    if (!c || d->interview != ZB_IV_BASIC || e->cluster != ZCL_CLUSTER_BASIC)
        return false;
    zcl_hdr_t h;
    if (!zcl_parse_hdr(e->data, e->len, &h))
        return false;
    // Basic attributes may also arrive as reports (Xiaomi announces model in a report)
    if (h.cmd != ZCL_CMD_READ_ATTR_RSP && h.cmd != ZCL_CMD_REPORT_ATTR)
        return false;
    zcl_parse_attrs(h.cmd, e->data + h.hdr_len, e->len - h.hdr_len, on_basic_attr, d);
    if (d->model[0])
        finish(c, true);
    return h.cmd == ZCL_CMD_READ_ATTR_RSP;
}

void zb_iv_tick(void)
{
    uint32_t now = zb_ms();
    for (int i = 0; i < IV_MAX; i++) {
        iv_ctx_t *c = &s_iv[i];
        if (!c->d || (int32_t)(now - c->deadline) < 0)
            continue;
        if (++c->retries >= IV_RETRIES) {
            // basic failed but descriptors are known: keep the device usable (generic) instead of FAILED
            finish(c, c->d->interview == ZB_IV_BASIC && c->d->n_ep);
            continue;
        }
        send_step(c);
    }
}
