// zb_core task: event queue, device ownership, dispatch (docs/ZIGBEE_INTERFACES.md §1).
#include <stdio.h>
#include <string.h>
#include "sdkconfig.h"
#include "xzg_zigbee.h"
#include "zb_core_int.h"
#include "zb_trace.h"
#include "zb_zclf.h"
#include "zb_lib.h"
#include "zb_power.h"

double zbh_opt_num(const zb_device_t *d, const char *key, double def); // handlers/handlers_priv.h: device/library options

#ifndef CONFIG_XZG_ZIGBEE_QUEUE_LEN
#define CONFIG_XZG_ZIGBEE_QUEUE_LEN 32
#endif

static const char *TAG = "zb_core";

static struct {
    xzg_zigbee_config_t cfg;
    char url[96];
    const zb_adapter_ops_t *a;
    zb_queue_t *q;
    zb_mutex_t *lock;
    volatile const char *state; // starting / up / down / error
    uint32_t permit_until, started, rx_drop, restart_at;
    uint8_t tsn;
    bool force_new;
} c = {.state = "down"};

esp_err_t zb_core_post(const zb_evt_t *e)
{
    if (!c.q || !zb_queue_send(c.q, e, 50)) {
        c.rx_drop++;
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t zb_cmd_post(zb_cmd_t cmd, uint64_t ieee, uint16_t arg, const void *data, uint16_t len)
{
    zb_evt_t e = {.type = ZB_EVT_CMD, .status = (uint8_t)cmd, .ieee = ieee, .nwk = arg};
    if (len) {
        e.data = zb_malloc(len + 1);
        if (!e.data)
            return ESP_ERR_NO_MEM;
        memcpy(e.data, data, len);
        e.data[len] = 0;
        e.len = len;
    }
    esp_err_t r = zb_core_post(&e);
    if (r != ESP_OK)
        zb_free(e.data);
    return r;
}

void zb_core_lock(void) { zb_mutex_lock(c.lock); }
void zb_core_unlock(void) { zb_mutex_unlock(c.lock); }
const zb_adapter_ops_t *zb_core_adapter(void) { return c.a; }
uint8_t zb_core_tsn(void) { return ++c.tsn; }
uint8_t zb_core_permit_left(void)
{
    int32_t l = (int32_t)(c.permit_until - zb_ms());
    return l > 0 ? (uint8_t)((l + 999) / 1000) : 0;
}

esp_err_t zb_core_send_zcl(const zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len)
{
    zb_aps_tx_t tx = {.dst_nwk = d->nwk, .dst_ep = ep, .src_ep = 1, .profile = 0x0104, .cluster = cluster, .data = zcl, .len = len,
                      .tsn = len >= 3 ? zcl[(zcl[0] & ZCL_FC_MANUF) ? 3 : 1] : 0};
    return c.a->send_aps(&tx);
}

esp_err_t zb_core_send_group(uint16_t group, uint8_t src_ep, uint16_t cluster, const uint8_t *zcl, uint16_t len)
{
    // APS multicast to a group (homed multicastRequest: destination endpoint 0xFF)
    zb_aps_tx_t tx = {.dst_nwk = group, .dst_ep = 0xFF, .src_ep = src_ep, .profile = 0x0104, .cluster = cluster, .group = true,
                      .data = zcl, .len = len, .tsn = len >= 3 ? zcl[(zcl[0] & ZCL_FC_MANUF) ? 3 : 1] : 0};
    return c.a->send_aps(&tx);
}

esp_err_t zb_core_save(const zb_device_t *d) { return zb_devdb_save(d); }

void zb_core_notify(const zb_device_t *d, const char *event)
{
    if (zb_hook_device_event)
        zb_hook_device_event(d, event);
}
static void notify_status(void)
{
    if (zb_hook_status)
        zb_hook_status();
}

// ------------------------------------------------------------ JSON snapshots
cJSON *zb_dev_json(const zb_device_t *d, bool full)
{
    static const char *types[] = {"coord", "router", "end"};
    static const char *libs[] = {"none", "pending", "ok", "missing", "generic"};
    char s[ZB_GROUP_ID_STR_MAX], n[5];
    cJSON *j = cJSON_CreateObject();
    zb_group_id_str(d->ieee, s); // "group_<id>" for a group device
    snprintf(n, sizeof(n), "%04x", d->nwk);
    cJSON_AddStringToObject(j, "ieee", s);
    cJSON_AddStringToObject(j, "nwk", n);
    cJSON_AddStringToObject(j, "name", d->name);
    cJSON_AddStringToObject(j, "manuf", d->manuf);
    cJSON_AddStringToObject(j, "model", d->model);
    cJSON_AddStringToObject(j, "fw", d->fw);
    cJSON_AddStringToObject(j, "type", types[d->logical_type < 3 ? d->logical_type : 2]);
    // homed device.cpp: library option "powerSource" overrides the value read from Basic 0x0007
    uint8_t ps = (uint8_t)zbh_opt_num(d, "powerSource", d->power_source);
    cJSON_AddStringToObject(j, "power", zb_ps_name(ps));
    cJSON_AddNumberToObject(j, "powerSource", ps);
    cJSON_AddNumberToObject(j, "lqi", d->lqi);
    cJSON_AddNumberToObject(j, "lastSeen", d->last_seen);
    cJSON_AddStringToObject(j, "interview", d->interview == ZB_IV_DONE ? "done" : zb_iv_name(d->interview));
    cJSON_AddStringToObject(j, "lib", libs[d->lib_state <= ZB_LIB_GENERIC ? d->lib_state : 0]);
    cJSON_AddBoolToObject(j, "active", d->active);
    cJSON_AddBoolToObject(j, "online", !d->offline);
    if (full) {
        cJSON *full_j = zb_devdb_to_json(d);
        cJSON *ep = cJSON_DetachItemFromObject(full_j, "ep");
        cJSON_AddItemToObject(j, "ep", ep);
        cJSON_Delete(full_j);
    }
    return j;
}

cJSON *zb_api_devices_json(void)
{
    cJSON *r = cJSON_CreateObject();
    cJSON *a = cJSON_AddArrayToObject(r, "devices");
    zb_core_lock();
    for (int i = 0; i < zb_dev_count(); i++)
        cJSON_AddItemToArray(a, zb_dev_json(zb_dev_at(i), false));
    zb_core_unlock();
    return r;
}

cJSON *zb_api_device_json(uint64_t ieee)
{
    zb_core_lock();
    zb_device_t *d = zb_dev_find(ieee);
    cJSON *j = d ? zb_dev_json(d, true) : NULL;
    zb_core_unlock();
    return j;
}

cJSON *xzg_zigbee_status_json(void)
{
    cJSON *j = cJSON_CreateObject();
    zb_adapter_info_t in = {0};
    if (c.a && c.a->get_info)
        c.a->get_info(&in);
    char s[17], p[5];
    cJSON_AddNumberToObject(j, "mode", c.a ? 1 : 0);
    cJSON_AddStringToObject(j, "state", (const char *)c.state);
    cJSON_AddStringToObject(j, "adapter", c.a ? c.a->name : "");
    cJSON_AddStringToObject(j, "fw", in.fw);
    zb_ieee_str(in.ieee, s);
    cJSON_AddStringToObject(j, "ieee", s);
    cJSON_AddNumberToObject(j, "channel", in.channel);
    snprintf(p, sizeof(p), "%04x", in.pan_id);
    cJSON_AddStringToObject(j, "panId", p);
    zb_net_params_t np;
    if (zb_kv_get("zbNet", &np, sizeof(np))) {
        zb_ieee_str(np.ext, s);
        cJSON_AddStringToObject(j, "extPanId", s);
    }
    cJSON_AddNumberToObject(j, "permitJoin", zb_core_permit_left());
    cJSON_AddNumberToObject(j, "devices", zb_dev_count());
    cJSON_AddNumberToObject(j, "maxDevices", c.cfg.max_devices);
    cJSON_AddNumberToObject(j, "rxDrop", c.rx_drop);
    cJSON_AddNumberToObject(j, "uptime", c.started ? (zb_ms() - c.started) / 1000 : 0);
    if (c.a) // transport stats of the coordinator link (own TCP/UART counters, independent of the UART bridge)
    {
        cJSON *t = cJSON_CreateObject();
        cJSON_AddStringToObject(t, "type", c.cfg.transport.url && !strncmp(c.cfg.transport.url, "tcp://", 6) ? "tcp" : "uart");
        cJSON_AddNumberToObject(t, "rx", in.tr.rx_bytes);
        cJSON_AddNumberToObject(t, "tx", in.tr.tx_bytes);
        cJSON_AddNumberToObject(t, "connects", in.tr.connects);
        cJSON_AddNumberToObject(t, "errors", in.tr.errors);
        cJSON_AddItemToObject(j, "transport", t);
    }
    return j;
}

// ------------------------------------------------------------ dispatch
static void touch(zb_device_t *d, uint8_t lqi)
{
    d->last_seen = zb_unix();
    d->seen_ms = zb_ms();
    if (lqi)
        d->lqi = lqi;
    if (!d->active || d->offline) {
        if (d->offline)
            zb_trace_ev("%s %04x online again", d->name, d->nwk);
        d->active = true;
        d->offline = false;
        zb_core_notify(d, "updated");
    }
}

static void on_annce(const zb_evt_t *e)
{
    char s[17];
    zb_ieee_str(e->ieee, s);
    zb_device_t *d = zb_dev_find(e->ieee);
    bool is_new = !d;
    if (!d) {
        d = zb_devdb_add(e->ieee, e->nwk);
        if (!d) {
            ZB_LOGW(TAG, "device limit %u reached, %s told to leave", c.cfg.max_devices, s);
            c.a->leave(e->ieee, e->nwk, false);
            zb_device_t tmp = {.ieee = e->ieee, .nwk = e->nwk};
            zb_core_notify(&tmp, "limitReached");
            return;
        }
    }
    bool nwk_changed = d->nwk != e->nwk;
    d->nwk = e->nwk;
    d->removed = false;
    if (e->status != 0xFF) {
        d->rx_on_idle = e->status & 0x08;
    }
    touch(d, 0);
    ZB_LOGI(TAG, "%s %s nwk %04x (%s)", s, is_new ? "joined" : "rejoined", e->nwk, e->status == 0xFF ? "tc" : "annce");
    if (is_new)
        zb_core_notify(d, "joined");
    if (d->interview != ZB_IV_DONE && d->interview != ZB_IV_FAILED) {
        if (d->interview == ZB_IV_NEW || e->status != 0xFF)
            zb_iv_start(d);
    } else if (nwk_changed)
        zb_devdb_save(d);
}

static void on_leave(const zb_evt_t *e)
{
    zb_device_t *d = zb_dev_find(e->ieee);
    char s[17];
    zb_ieee_str(e->ieee, s);
    ZB_LOGI(TAG, "%s left (rejoin %u)", s, e->status);
    if (!d || e->status)
        return;
    zb_iv_forget(d);
    d->removed = true;
    zb_core_notify(d, "left");
    zb_devdb_remove(d);
}

static void on_aps(const zb_evt_t *e)
{
    zb_device_t *d = zb_dev_find_nwk(e->nwk);
    if (!d) { // not in the DB (lost/erased file system): ask its IEEE address, then it is (re)added and interviewed
        static uint16_t last_nwk;
        static uint32_t last_ms;
        if (e->nwk != last_nwk || zb_ms() - last_ms > 30000) {
            last_nwk = e->nwk;
            last_ms = zb_ms();
            uint8_t b[4] = {e->nwk & 0xFF, e->nwk >> 8, 0, 0}; // nwk, single response, start 0
            c.a->send_zdo(e->nwk, 0x0001, b, 4);
            ZB_LOGW(TAG, "aps from unknown %04x cluster %04x: IEEE_addr_req", e->nwk, e->cluster);
        }
        return;
    }
    touch(d, e->lqi);
    if (e->profile == 0xA1E0 || !e->len)
        return;
    if (zb_iv_on_zcl(d, e))
        return;
    if (e->cluster == ZCL_CLUSTER_GROUPS && e->profile == 0x0104)
        zb_group_on_zcl(d, e); // answers to Add/Remove/View/Get membership/Remove all groups
    zcl_hdr_t h;
    if (zcl_parse_hdr(e->data, e->len, &h) && !(h.fc & ZCL_FC_CLUSTER) && h.cmd == ZCL_CMD_REPORT_ATTR && !(h.fc & ZCL_FC_DISABLE_DEFRSP) && !e->status) {
        uint8_t r[8];
        size_t n = zcl_build_default_rsp(r, sizeof(r), h.fc, h.manuf, h.tsn, h.cmd, 0);
        zb_aps_tx_t tx = {.dst_nwk = d->nwk, .dst_ep = e->src_ep, .src_ep = e->dst_ep, .profile = e->profile, .cluster = e->cluster, .data = r, .len = n, .tsn = h.tsn};
        c.a->send_aps(&tx);
    }
    if (zb_hook_aps_rx)
        zb_hook_aps_rx(d, e);
}

static void on_cmd(const zb_evt_t *e)
{
    zb_device_t *d = e->ieee ? zb_dev_find(e->ieee) : NULL;
    switch ((zb_cmd_t)e->status) {
    case ZB_CMD_PERMIT: {
        uint8_t t = e->nwk > 254 ? 254 : (uint8_t)e->nwk;
        if (c.a->permit_join(t, 0xFFFC) == ESP_OK) {
            c.permit_until = zb_ms() + t * 1000u;
            ZB_LOGI(TAG, "permit join %u s", t);
            notify_status();
        }
        break;
    }
    case ZB_CMD_REMOVE:
        if (!d)
            break;
        if (!e->tsn)
            c.a->leave(d->ieee, d->nwk, false);
        zb_iv_forget(d);
        d->removed = true;
        zb_core_notify(d, "left");
        zb_devdb_remove(d);
        break;
    case ZB_CMD_RENAME:
        if (d && e->data) {
            snprintf(d->name, sizeof(d->name), "%s", (const char *)e->data);
            zb_devdb_save(d);
            zb_core_notify(d, "updated");
        }
        break;
    case ZB_CMD_REINTERVIEW:
        if (d)
            zb_iv_start(d);
        break;
    case ZB_CMD_LIB_DONE:
        if (e->len >= 4) {
            uint32_t h = (uint32_t)e->data[0] | (e->data[1] << 8) | (e->data[2] << 16) | ((uint32_t)e->data[3] << 24);
            for (int i = 0; i < zb_dev_count(); i++) {
                zb_device_t *x = zb_dev_at(i);
                if (x->lib_hash != h || !e->nwk)
                    continue;
                if (e->nwk == 1) {
                    if (!x->desc)
                        x->desc = (struct zb_desc *)zb_lib_get(h);
                    x->lib_state = x->desc ? ZB_LIB_OK : ZB_LIB_GENERIC;
                } else {
                    if (x->desc) { // generic mode: handlers by cluster
                        zb_lib_release((const zb_desc_t *)x->desc);
                        x->desc = NULL;
                    }
                    x->lib_state = e->nwk == 2 ? ZB_LIB_MISSING : ZB_LIB_GENERIC;
                }
                zb_core_notify(x, "library");
            }
        }
        break;
    case ZB_CMD_GLUE:
        if (e->data && zb_glue_cmd)
            zb_glue_cmd((const char *)e->data);
        break;
    case ZB_CMD_SET:
        if (!d && zb_is_group(e->ieee)) { // T/zigbee/group_<id>/set: action to the group
            if (!e->data || !zb_glue_group_set)
                break;

            cJSON *v = cJSON_Parse((const char *)e->data);
            int n = cJSON_IsObject(v) ? zb_glue_group_set(zb_group_of(e->ieee), v) : -1;
            if (n <= 0)
                ZB_LOGW(TAG, "group %u set %s: nothing sent (%d)", zb_group_of(e->ieee), (const char *)e->data, n);
            cJSON_Delete(v);
        }
        break;
    }
}

static void dispatch(const zb_evt_t *e)
{
    switch (e->type) {
    case ZB_EVT_NET_UP:
        c.state = "up";
        notify_status();
        break;
    case ZB_EVT_NET_DOWN:
        c.state = "down";
        c.restart_at = zb_ms() + 2000;
        notify_status();
        break;
    case ZB_EVT_ADAPTER_ERR:
        c.state = "error";
        c.restart_at = zb_ms() + 5000;
        notify_status();
        break;
    case ZB_EVT_DEV_ANNCE: on_annce(e); break;
    case ZB_EVT_DEV_LEAVE: on_leave(e); break;
    case ZB_EVT_APS_RX: on_aps(e); break;
    case ZB_EVT_ZDO_RX: {
        zb_device_t *d = zb_dev_find_nwk(e->nwk);
        if (!d && e->cluster == 0x8001 && e->len >= 11 && !e->data[0]) { // IEEE_addr_rsp of an unknown sender -> join it
            zb_evt_t a = {.type = ZB_EVT_DEV_ANNCE, .nwk = (uint16_t)(e->data[9] | (e->data[10] << 8)), .status = 0xFF};
            for (int k = 8; k >= 1; k--)
                a.ieee = (a.ieee << 8) | e->data[k];
            on_annce(&a);
            d = zb_dev_find_nwk(e->nwk);
        }
        if (zb_hook_zdo_rx)
            zb_hook_zdo_rx(d, e); // d == NULL for the coordinator (nwk 0) and unknown senders
        if (d) {
            touch(d, 0);
            if ((e->cluster == 0x8021 || e->cluster == 0x8022) && e->len)
                ZB_LOGI(TAG, "%s %04x: %s rsp status 0x%02x", d->name, d->nwk, e->cluster == 0x8021 ? "bind" : "unbind", e->data[0]);
            zb_iv_on_zdo(d, e);
        }
        break;
    }
    case ZB_EVT_TX_STATUS:
        if (e->status)
            ZB_LOGW(TAG, "tx tsn %u failed, status 0x%02x (%s)", e->tsn, e->status, zb_trace_txerr(e->status));
        break;
    case ZB_EVT_PERMIT:
        c.permit_until = zb_ms() + e->status * 1000u;
        notify_status();
        break;
    case ZB_EVT_CMD: on_cmd(e); break;
    }
}

static bool bring_up(void)
{
    c.state = "starting";
    esp_err_t r = zb_network_start(c.a, c.cfg.channel, c.force_new);
    c.force_new = false;
    c.state = r == ESP_OK ? "up" : "error";
    notify_status();
    return r == ESP_OK;
}

static void tick(void)
{
    zb_iv_tick();
    zb_group_tick(zb_ms());
    if (zb_glue_tick)
        zb_glue_tick();
    if (c.restart_at && (int32_t)(zb_ms() - c.restart_at) >= 0) {
        c.restart_at = 0;
        ZB_LOGW(TAG, "restarting adapter (transport + network)");
        c.a->deinit();
        if (c.a->init(&c.cfg.transport) != ESP_OK || !bring_up())
            c.restart_at = zb_ms() + 15000;
    }
    static uint32_t last_iv;
    if (zb_ms() - last_iv > 10000) { // deferred interviews (queue was full)
        last_iv = zb_ms();
        for (int i = 0; i < zb_dev_count(); i++) {
            zb_device_t *d = zb_dev_at(i);
            if (d->interview == ZB_IV_NEW && d->active)
                zb_iv_start(d);
        }
    }
}

static void core_task(void *arg)
{
    (void)arg;
    zb_evt_t e;
    c.state = "starting";
    if (c.a->init(&c.cfg.transport) != ESP_OK || !bring_up()) {
        ZB_LOGE(TAG, "adapter start failed, retry in 15 s");
        c.state = "error";
        c.restart_at = zb_ms() + 15000;
    }
    uint32_t last = zb_ms();
    for (;;) {
        if (zb_queue_recv(c.q, &e, 100)) {
            zb_core_lock();
            dispatch(&e);
            zb_core_unlock();
            zb_free(e.data);
        }
        if (zb_ms() - last >= 100) {
            last = zb_ms();
            zb_core_lock();
            tick();
            zb_core_unlock();
        }
    }
}

esp_err_t xzg_zigbee_start(const xzg_zigbee_config_t *cfg)
{
    if (c.q)
        return ESP_ERR_INVALID_STATE;
    c.cfg = *cfg;
    snprintf(c.url, sizeof(c.url), "%s", cfg->transport.url ? cfg->transport.url : "");
    c.cfg.transport.url = c.url;
    switch (cfg->adapter) {
    case ZB_ADP_ZSTACK: c.a = &zb_adapter_zstack; break;
    case ZB_ADP_EZSP: c.a = &zb_adapter_ezsp; break;
    default: ZB_LOGE(TAG, "adapter %d not supported yet", cfg->adapter); return ESP_ERR_NOT_SUPPORTED;
    }
    c.q = zb_queue_new(sizeof(zb_evt_t), CONFIG_XZG_ZIGBEE_QUEUE_LEN);
    c.lock = zb_mutex_new();
    if (!c.q || !c.lock)
        return ESP_ERR_NO_MEM;
    zb_port_set_root(cfg->fs_root);
    zb_devdb_init(zb_fs_root(), cfg->max_devices);
    zb_devdb_load();
    zb_groups_init();
    if (zb_glue_init)
        zb_glue_init(cfg->lib_url);
    c.started = zb_ms();
    if (!zb_task("zb_core", core_task, NULL, 8192, 5))
        return ESP_ERR_NO_MEM;
    return ESP_OK;
}

esp_err_t zb_permit_join(uint8_t seconds) { return zb_cmd_post(ZB_CMD_PERMIT, 0, seconds, NULL, 0); }
void zb_core_force_new_network(void) { c.force_new = true; }
void zb_core_forget_network(void)
{
    zb_net_params_t p;
    memset(&p, 0, sizeof(p)); // magic 0 = no saved network
    zb_kv_set("zbNet", &p, sizeof(p));
}

void zb_devdb_set_max(uint16_t max_devices);
void zb_core_set_max_devices(uint16_t n)
{
    zb_core_lock();
    zb_devdb_set_max(n);
    c.cfg.max_devices = n;
    zb_core_unlock();
}
