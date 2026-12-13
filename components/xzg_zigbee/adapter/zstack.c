// TI Z-Stack (CC2652/CC1352, Z-Stack 3.x.0) MT driver. Contract: docs/ZIGBEE_INTERFACES.md §1.
// Reference: homed-zigbee zstack.cpp (GPL-3). Written from scratch in C.
#include <stdio.h>
#include <string.h>
#include "mt.h"
#include "zb_adapter.h"
#include "zb_port.h"
#include "zb_trace.h"
#include "zb_transport.h"

static const char *TAG = "zstack";

#define SREQ_TIMEOUT 2000
#define COORD_STARTED 0x09
#define ZB_EP_HA 1
#define ZB_EP_GP 242

static struct {
    const zb_transport_t *tr;
    zb_transport_cfg_t cfg;
    char url[96];
    mt_parser_t parser;
    zb_mutex_t *req_mtx;  // one SREQ at a time
    zb_mutex_t *tx_mtx;   // raw writes
    zb_sem_t *srsp_sem;
    volatile uint16_t srsp_want;
    mt_frame_t srsp;
    zb_sem_t *areq_sem;   // one AREQ waiter
    volatile uint16_t areq_want;
    volatile int areq_arg; // -1 any, else first data byte must match
    mt_frame_t areq;
    volatile bool rx_run, rx_alive, link_up;
    volatile uint8_t dev_state;
    uint8_t zdo_tsn;
    zb_adapter_info_t info;
    uint8_t product; // 0 = 1.2, 1 = 3.x.0, 2 = 3.0.x
    uint32_t rx_frames, tx_frames;
} z;

// ---------------------------------------------------------------- low level
static esp_err_t write_frame(uint16_t cmd, const uint8_t *d, uint8_t len)
{
    uint8_t buf[MT_MAX_DATA + 5];
    size_t n = mt_encode(cmd, d, len, buf, sizeof(buf));
    if (!n)
        return ESP_ERR_INVALID_SIZE;
    zb_mutex_lock(z.tx_mtx);
    int w = z.tr->write(buf, n);
    zb_mutex_unlock(z.tx_mtx);
    z.tx_frames++;
    zb_trace_frame('>', cmd, d, len);
    return w == (int)n ? ESP_OK : ESP_FAIL;
}

// SREQ -> SRSP. out may be NULL. Returns ESP_OK if SRSP received; status = first data byte.
static esp_err_t sreq_to(uint16_t cmd, const uint8_t *d, uint8_t len, mt_frame_t *out, uint32_t to)
{
    if (!z.link_up)
        return ESP_ERR_INVALID_STATE;
    zb_mutex_lock(z.req_mtx);
    zb_sem_reset(z.srsp_sem);
    z.srsp_want = cmd | 0x4000; // 0x2xxx -> 0x6xxx
    esp_err_t e = write_frame(cmd, d, len);
    if (e == ESP_OK && !zb_sem_take(z.srsp_sem, to))
        e = ESP_ERR_TIMEOUT;
    z.srsp_want = 0;
    if (e == ESP_OK && out)
        *out = z.srsp;
    zb_mutex_unlock(z.req_mtx);
    if (e != ESP_OK)
        ZB_LOGW(TAG, "SREQ %04x: %s", cmd, e == ESP_ERR_TIMEOUT ? "timeout" : "write failed");
    if (e == ESP_ERR_TIMEOUT)
        zb_trace_ev("timeout SREQ %04x (%u ms)", cmd, (unsigned)to);
    return e;
}

static esp_err_t sreq(uint16_t cmd, const uint8_t *d, uint8_t len, mt_frame_t *out)
{
    return sreq_to(cmd, d, len, out, SREQ_TIMEOUT);
}

// SREQ whose SRSP is a single status byte; returns ESP_FAIL on non-zero status
static esp_err_t sreq_st(uint16_t cmd, const uint8_t *d, uint8_t len)
{
    mt_frame_t f;
    esp_err_t e = sreq(cmd, d, len, &f);
    if (e == ESP_OK && f.len && f.data[0]) {
        ZB_LOGW(TAG, "SREQ %04x status 0x%02x", cmd, f.data[0]);
        return ESP_FAIL;
    }
    return e;
}

static void areq_arm(uint16_t cmd, int arg)
{
    zb_sem_reset(z.areq_sem);
    z.areq_arg = arg;
    z.areq_want = cmd;
}
static bool areq_wait(uint32_t ms)
{
    bool ok = zb_sem_take(z.areq_sem, ms);
    z.areq_want = 0;
    return ok;
}

static void post(const zb_evt_t *e) { zb_core_post(e); }

static void post_data(zb_evt_t *e, const uint8_t *d, uint16_t len)
{
    e->len = len;
    e->data = NULL;
    if (len) {
        e->data = zb_malloc(len);
        if (!e->data)
            return;
        memcpy(e->data, d, len);
    }
    if (zb_core_post(e) != ESP_OK && e->data)
        zb_free(e->data); // core did not take ownership
}

// ---------------------------------------------------------------- rx
static void on_areq(const mt_frame_t *f)
{
    const uint8_t *d = f->data;
    zb_evt_t e = {0};
    switch (f->cmd) {
    case MT_AF_INCOMING_MSG: // group2 cluster2 src2 srcEp dstEp bcast lqi sec ts4 tsn len data
        if (f->len < 17 || f->len < 17 + d[16])
            break;
        e.type = ZB_EVT_APS_RX;
        e.cluster = mt_le16(d + 2);
        e.nwk = mt_le16(d + 4);
        e.src_ep = d[6];
        e.dst_ep = d[7];
        e.lqi = d[9];
        e.tsn = d[15];
        e.profile = e.dst_ep == ZB_EP_GP ? 0xA1E0 : 0x0104;
        e.status = mt_le16(d) ? 1 : 0; // 1 = group addressed
        zb_trace_ev("zcl rx %04x ep %u->%u cl %04x lqi %u %s cmd %02x len %u", e.nwk, e.src_ep, e.dst_ep, e.cluster, e.lqi,
                    d[16] >= 3 && (d[17] & 1) ? "spec" : "glob", d[16] >= 3 ? d[17 + ((d[17] & 4) ? 3 : 1) + 1] : 0xFF, d[16]);
        post_data(&e, d + 17, d[16]);
        break;
    case MT_ZDO_MSG_CB_INCOMING: // src2 bcast cluster2 sec seq macDst2 payload
        if (f->len < 9)
            break;
        e.type = ZB_EVT_ZDO_RX;
        e.nwk = mt_le16(d);
        e.cluster = mt_le16(d + 3);
        e.tsn = d[6];
        zb_trace_ev("zdo rx %04x cl %04x len %u", e.nwk, e.cluster, f->len - 9);
        post_data(&e, d + 9, f->len - 9);
        break;
    case MT_ZDO_END_DEVICE_ANNCE_IND: // src2 nwk2 ieee8 cap
        if (f->len < 13)
            break;
        e.type = ZB_EVT_DEV_ANNCE;
        e.nwk = mt_le16(d + 2);
        e.ieee = mt_le64(d + 4);
        e.status = d[12]; // MAC capabilities
        zb_trace_ev("annce %016llx nwk %04x cap %02x (%s)", (unsigned long long)e.ieee, e.nwk, d[12], d[12] & 2 ? "router" : "end device");
        post(&e);
        break;
    case MT_ZDO_TC_DEV_IND: // nwk2 ieee8 parent2
        if (f->len < 10)
            break;
        e.type = ZB_EVT_DEV_ANNCE;
        e.nwk = mt_le16(d);
        e.ieee = mt_le64(d + 2);
        e.status = 0xFF; // capabilities unknown (trust-center join indication)
        zb_trace_ev("tc join %016llx nwk %04x parent %04x", (unsigned long long)e.ieee, e.nwk, mt_le16(d + 10));
        post(&e);
        break;
    case MT_ZDO_LEAVE_IND: // src2 ieee8 request remove rejoin
        if (f->len < 13)
            break;
        e.type = ZB_EVT_DEV_LEAVE;
        e.nwk = mt_le16(d);
        e.ieee = mt_le64(d + 2);
        e.status = d[12]; // rejoin
        zb_trace_ev("leave %016llx nwk %04x request %u remove %u rejoin %u", (unsigned long long)e.ieee, e.nwk, d[10], d[11], d[12]);
        post(&e);
        break;
    case MT_AF_DATA_CONFIRM: // status ep tsn
        if (f->len < 3)
            break;
        e.type = ZB_EVT_TX_STATUS;
        e.status = d[0];
        e.src_ep = d[1];
        e.tsn = d[2];
        if (d[0])
            zb_trace_ev("tx error tsn %u ep %u: 0x%02x %s", d[2], d[1], d[0], zb_trace_txerr(d[0]));
        post(&e);
        break;
    case MT_ZDO_PERMIT_JOIN_IND:
        if (f->len < 1)
            break;
        e.type = ZB_EVT_PERMIT;
        e.status = d[0];
        zb_trace_ev("permit join %u s", d[0]);
        post(&e);
        break;
    case MT_ZDO_SRC_RTG_IND: // dst2 count relays2*n
        if (f->len >= 3) {
            char r[48] = "";
            for (unsigned i = 0, o = 0; i < d[2] && 3 + 2 * i + 1 < f->len && o + 6 < sizeof(r); i++)
                o += snprintf(r + o, sizeof(r) - o, " %04x", mt_le16(d + 3 + 2 * i));
            zb_trace_ev("route %04x via%s%s", mt_le16(d), d[2] ? "" : " direct", r);
        }
        break;
    case MT_ZDO_STATE_CHANGE_IND:
        if (f->len < 1)
            break;
        ZB_LOGI(TAG, "device state %u", d[0]);
        if (d[0] == COORD_STARTED && z.dev_state != COORD_STARTED && z.info.up) {
            e.type = ZB_EVT_NET_UP;
            post(&e);
        }
        z.dev_state = d[0];
        break;
    case MT_SYS_RESET_IND:
        ZB_LOGW(TAG, "adapter reset (reason %u)", f->len ? d[0] : 0);
        if (z.info.up) {
            z.info.up = false;
            e.type = ZB_EVT_NET_DOWN;
            post(&e);
        }
        z.dev_state = 0;
        break;
    case MT_APP_CNF_BDB_COMMISSIONING_NOTIFICATION:
        if (f->len >= 2)
            ZB_LOGI(TAG, "bdb commissioning status %u mode %u", d[0], d[1]);
        break;
    default:
        break;
    }
}

static void on_frame(const mt_frame_t *f, void *arg)
{
    (void)arg;
    z.rx_frames++;
    zb_trace_frame('<', f->cmd, f->data, f->len);
    uint8_t t = mt_type(f->cmd);
    if (t == MT_TYPE_SRSP) {
        if (z.srsp_want == f->cmd) {
            z.srsp = *f;
            z.srsp_want = 0;
            zb_sem_give(z.srsp_sem);
        } else
            ZB_LOGD(TAG, "unexpected SRSP %04x", f->cmd);
        return;
    }
    if (t != MT_TYPE_AREQ)
        return;
    if (z.areq_want == f->cmd && (z.areq_arg < 0 || (f->len && f->data[0] == z.areq_arg))) {
        z.areq = *f;
        z.areq_want = 0;
        zb_sem_give(z.areq_sem);
    }
    on_areq(f);
}

static void rx_task(void *arg)
{
    (void)arg;
    uint8_t buf[256];
    z.rx_alive = true;
    while (z.rx_run) {
        if (!z.link_up) {
            zb_sleep(3000);
            if (!z.rx_run)
                break;
            if (z.tr->open(&z.cfg) == ESP_OK) {
                mt_parser_reset(&z.parser);
                z.link_up = true;
                ZB_LOGI(TAG, "transport reconnected");
            }
            continue;
        }
        int n = z.tr->read(buf, sizeof(buf), 200);
        if (n > 0)
            mt_parser_feed(&z.parser, buf, n, on_frame, NULL);
        else if (n < 0) {
            ZB_LOGW(TAG, "transport lost");
            z.link_up = false;
            z.tr->close();
            zb_evt_t e = {.type = ZB_EVT_ADAPTER_ERR, .status = 1};
            post(&e);
        }
    }
    z.rx_alive = false;
    zb_task_exit();
}

// ---------------------------------------------------------------- NV helpers
static esp_err_t nv_read(uint16_t id, uint8_t offset, uint8_t *out, uint8_t *len)
{
    uint8_t d[3];
    mt_put16(d, id);
    d[2] = offset;
    mt_frame_t f;
    esp_err_t e = sreq(MT_SYS_OSAL_NV_READ, d, 3, &f);
    if (e != ESP_OK)
        return e;
    if (f.len < 2 || f.data[0])
        return ESP_ERR_NOT_FOUND;
    uint8_t l = f.data[1];
    if (l > f.len - 2)
        l = f.len - 2;
    if (l > *len)
        l = *len;
    memcpy(out, f.data + 2, l);
    *len = l;
    return ESP_OK;
}

static esp_err_t nv_write(uint16_t id, const uint8_t *val, uint8_t len)
{
    uint8_t d[MT_MAX_DATA];
    mt_put16(d, id);
    d[2] = 0;
    d[3] = len;
    memcpy(d + 4, val, len);
    esp_err_t e = sreq_st(MT_SYS_OSAL_NV_WRITE, d, 4 + len);
    if (e == ESP_FAIL) { // item may not exist: init then write
        uint8_t ini[MT_MAX_DATA];
        mt_put16(ini, id);
        mt_put16(ini + 2, len);
        ini[4] = len;
        memcpy(ini + 5, val, len);
        mt_frame_t f;
        if (sreq(MT_SYS_OSAL_NV_ITEM_INIT, ini, 5 + len, &f) == ESP_OK && f.len && (f.data[0] == 0 || f.data[0] == 9))
            e = sreq_st(MT_SYS_OSAL_NV_WRITE, d, 4 + len);
    }
    if (e != ESP_OK)
        ZB_LOGE(TAG, "NV write %04x failed", id);
    return e;
}

// NIB: channel, pan, ext pan. Returns false if no network.
static bool read_nib(uint8_t *ch, uint16_t *pan, uint64_t *ext)
{
    uint8_t nib[128];
    uint8_t len = sizeof(nib);
    if (nv_read(ZCD_NV_NIB, 0, nib, &len) != ESP_OK || len < MT_NIB_MIN_LEN)
        return false;
    *ch = nib[MT_NIB_OFF_CHANNEL];
    *pan = mt_le16(nib + MT_NIB_OFF_PANID);
    *ext = mt_le64(nib + MT_NIB_OFF_EXTPAN);
    return *pan != 0xFFFF;
}

// ---------------------------------------------------------------- ops
static esp_err_t soft_reset(void)
{
    uint8_t one = 1, skip = 0xEF; // skip serial bootloader
    zb_mutex_lock(z.tx_mtx);
    z.tr->write(&skip, 1);
    zb_mutex_unlock(z.tx_mtx);
    zb_sleep(100);
    areq_arm(MT_SYS_RESET_IND, -1);
    write_frame(MT_SYS_RESET_REQ, &one, 1);
    bool ok = areq_wait(6000);
    ZB_LOGI(TAG, "soft reset: %s", ok ? "reset ind" : "no reset ind");
    zb_sleep(ok ? 200 : 1000);
    return ok ? ESP_OK : ESP_ERR_TIMEOUT;
}

// Hard reset (local UART): RST line pulse from the glue (zb_ctl sequence), then wait for SYS_RESET_IND.
static esp_err_t hard_reset(void)
{
    areq_arm(MT_SYS_RESET_IND, -1);
    z.cfg.hw_reset();
    bool ok = areq_wait(6000);
    ZB_LOGI(TAG, "hard reset: %s", ok ? "reset ind" : "no reset ind");
    zb_sleep(ok ? 200 : 1000);
    return ok ? ESP_OK : ESP_ERR_TIMEOUT;
}

static esp_err_t zs_reset(bool hard)
{
    if (hard && z.cfg.hw_reset && hard_reset() == ESP_OK)
        return ESP_OK;
    return soft_reset();
}

static esp_err_t read_version(void)
{
    mt_frame_t f;
    esp_err_t e = ESP_FAIL;
    for (int i = 0; i < 3 && e != ESP_OK; i++)
        e = sreq(MT_SYS_PING, NULL, 0, &f);
    if (e != ESP_OK)
        return e;
    if ((e = sreq(MT_SYS_VERSION, NULL, 0, &f)) != ESP_OK)
        return e;
    if (f.len < 5)
        return ESP_FAIL;
    z.product = f.data[1];
    uint32_t build = f.len >= 9 ? mt_le32(f.data + 5) : 0;
    const char *pn = z.product == 1 ? "3.x.0" : z.product == 2 ? "3.0.x" : "1.2";
    snprintf(z.info.name, sizeof(z.info.name), "zstack");
    snprintf(z.info.fw, sizeof(z.info.fw), "Z-Stack %s %lu", pn, (unsigned long)build);
    ZB_LOGI(TAG, "version %u.%u.%u product %s build %lu", f.data[2], f.data[3], f.data[4], pn, (unsigned long)build);
    if ((e = sreq(MT_UTIL_GET_DEVICE_INFO, NULL, 0, &f)) == ESP_OK && f.len >= 14 && !f.data[0]) {
        z.info.ieee = mt_le64(f.data + 1);
        z.dev_state = f.data[12];
    }
    return ESP_OK;
}

static esp_err_t zs_init(const zb_transport_cfg_t *t)
{
    zb_mutex_t *m1 = z.req_mtx, *m2 = z.tx_mtx; // re-init after a failed start: keep the OS objects
    zb_sem_t *s1 = z.srsp_sem, *s2 = z.areq_sem;
    memset(&z, 0, sizeof(z));
    z.req_mtx = m1 ? m1 : zb_mutex_new();
    z.tx_mtx = m2 ? m2 : zb_mutex_new();
    z.srsp_sem = s1 ? s1 : zb_sem_new();
    z.areq_sem = s2 ? s2 : zb_sem_new();
    z.cfg = *t;
    snprintf(z.url, sizeof(z.url), "%s", t->url ? t->url : "");
    z.cfg.url = z.url;
    z.tr = zb_transport_for(&z.cfg);
    if (!z.tr)
        return ESP_ERR_NOT_SUPPORTED;
    mt_parser_reset(&z.parser);
    esp_err_t e = z.tr->open(&z.cfg);
    if (e != ESP_OK)
        return e;
    z.link_up = true;
    z.rx_run = true;
    if (!zb_task("zb_rx", rx_task, NULL, 4096, 6))
        return ESP_ERR_NO_MEM;
    zs_reset(true); // clean state (GPIO reset on a local UART); tolerate missing reset ind (some bridges swallow it)
    e = read_version();
    if (e != ESP_OK)
        ZB_LOGE(TAG, "adapter does not answer (ping/version)");
    return e;
}

static esp_err_t register_endpoints(void)
{
    static const uint16_t zdo_cl[] = {0x0002, 0x0004, 0x0005, 0x0021, 0x0022, 0x0031, 0x0032, 0x0033, 0x0034, 0x0001, 0x0000};
    for (size_t i = 0; i < sizeof(zdo_cl) / sizeof(zdo_cl[0]); i++) {
        uint8_t d[2];
        mt_put16(d, zdo_cl[i] | 0x8000);
        sreq(MT_ZDO_MSG_CB_REGISTER, d, 2, NULL);
    }
    // ep 1: HA gateway; in: basic, identify, time, ota, out: common client clusters
    static const uint16_t in[] = {0x0000, 0x0003, 0x000A, 0x0019, 0x0501};
    static const uint16_t out[] = {0x0000, 0x0001, 0x0003, 0x0004, 0x0005, 0x0006, 0x0008, 0x0020, 0x0101, 0x0102, 0x0201, 0x0300, 0x0400, 0x0402, 0x0405, 0x0406, 0x0500, 0x0702, 0x0B04};
    uint8_t d[96], *p = d;
    *p++ = ZB_EP_HA;
    p = mt_put16(p, 0x0104);
    p = mt_put16(p, 0x0005); // configuration tool
    *p++ = 0; // version
    *p++ = 0; // latency
    *p++ = sizeof(in) / 2;
    for (size_t i = 0; i < sizeof(in) / 2; i++)
        p = mt_put16(p, in[i]);
    *p++ = sizeof(out) / 2;
    for (size_t i = 0; i < sizeof(out) / 2; i++)
        p = mt_put16(p, out[i]);
    mt_frame_t f;
    esp_err_t e = sreq(MT_AF_REGISTER, d, p - d, &f);
    if (e == ESP_OK && f.len && f.data[0] && f.data[0] != 0xB8) // 0xB8 = already registered
        ZB_LOGW(TAG, "AF_REGISTER ep1 status %02x", f.data[0]);
    // ep 242: green power proxy
    uint8_t g[] = {ZB_EP_GP, 0xE0, 0xA1, 0x61, 0x00, 0, 0, 1, 0x21, 0x00, 1, 0x21, 0x00};
    sreq(MT_AF_REGISTER, g, sizeof(g), NULL);
    return ESP_OK;
}

static esp_err_t commission(const zb_network_cfg_t *n)
{
    uint8_t v = 0x03; // clear config + state on next start
    ZB_LOGW(TAG, "forming new network: channel %u pan %04x", n->channel, n->pan_id);
    if (nv_write(ZCD_NV_STARTUP_OPTION, &v, 1) != ESP_OK)
        return ESP_FAIL;
    soft_reset();
    uint8_t b[16];
    v = 0;
    esp_err_t e = nv_write(ZCD_NV_LOGICAL_TYPE, &v, 1);
    // homed restoreBackup: form a TEMPORARY network (random pan/ext, same channel + key), then patch the NIB
    // with the target params. Forming directly with the target PAN fails (bdb status 8) while routers of the
    // old network are still beaconing that PAN on the channel.
    mt_put16(b, (uint16_t)(1 + zb_rand() % 0xFFF0));
    if (e == ESP_OK)
        e = nv_write(ZCD_NV_PANID, b, 2);
    mt_put64(b, ((uint64_t)zb_rand() << 32) | zb_rand());
    if (e == ESP_OK)
        e = nv_write(ZCD_NV_EXTENDED_PAN_ID, b, 8);
    mt_put32(b, 1UL << n->channel);
    if (e == ESP_OK)
        e = nv_write(ZCD_NV_CHANLIST, b, 4);
    if (e == ESP_OK)
        e = nv_write(ZCD_NV_PRECFGKEY, n->net_key, 16);
    v = 1;
    if (e == ESP_OK)
        e = nv_write(ZCD_NV_PRECFGKEYS_ENABLE, &v, 1);
    if (e == ESP_OK)
        e = nv_write(ZCD_NV_ZDO_DIRECT_CB, &v, 1);
    return e;
}

static esp_err_t nv_write_ex(uint16_t id, uint16_t sub, const uint8_t *val, uint8_t len)
{
    uint8_t d[MT_MAX_DATA];
    d[0] = 1; // ZSTACK nv system
    mt_put16(d + 1, id);
    mt_put16(d + 3, sub);
    mt_put16(d + 5, 0);
    d[7] = len;
    memcpy(d + 8, val, len);
    return sreq_st(MT_SYS_NV_WRITE, d, 8 + len);
}

#define ZS_FRAME_COUNTER 0x01000000UL // no backup of the old counter: start far above anything devices saw

// homed ZStack::restoreBackup without device tables: put the target pan/ext/channel into the temporary NIB.
static esp_err_t restore_params(const zb_network_cfg_t *n)
{
    uint8_t nib[128], len = 0;
    for (int i = 0; i < 10; i++) {
        len = sizeof(nib);
        if (nv_read(ZCD_NV_NIB, 0, nib, &len) == ESP_OK && len >= MT_NIB_MIN_LEN && mt_le16(nib + MT_NIB_OFF_PANID) != 0xFFFF)
            break;
        len = 0;
        zb_sleep(3000);
    }
    if (len < MT_NIB_MIN_LEN) {
        ZB_LOGE(TAG, "restore: temporary network not formed");
        return ESP_FAIL;
    }
    nib[MT_NIB_OFF_CHANNEL] = n->channel;
    mt_put16(nib + MT_NIB_OFF_PANID, n->pan_id);
    mt_put64(nib + MT_NIB_OFF_EXTPAN, n->ext_pan_id);
    mt_put32(nib + MT_NIB_OFF_CHANLIST, 1UL << n->channel);
    uint8_t b[24];
    esp_err_t e = nv_write(ZCD_NV_NIB, nib, len);
    uint8_t st = 0;
    if (e == ESP_OK)
        e = nv_write(ZCD_NV_STARTUP_OPTION, &st, 1);
    mt_put64(b, n->ext_pan_id);
    if (e == ESP_OK)
        e = nv_write(ZCD_NV_EXTENDED_PAN_ID, b, 8);
    if (e == ESP_OK)
        e = nv_write(ZCD_NV_APS_USE_EXT_PANID, b, 8);
    b[0] = 0; // key seq 0 + key
    memcpy(b + 1, n->net_key, 16);
    if (e == ESP_OK)
        e = nv_write(ZCD_NV_NWK_ACTIVE_KEY_INFO, b, 17);
    if (e == ESP_OK)
        e = nv_write(ZCD_NV_NWK_ALTERN_KEY_INFO, b, 17);
    mt_put16(b, n->pan_id);
    if (e == ESP_OK)
        e = nv_write(ZCD_NV_PANID, b, 2);
    mt_put32(b, ZS_FRAME_COUNTER);
    mt_put64(b + 4, n->ext_pan_id);
    if (e == ESP_OK && nv_write_ex(ZCD_NV_EX_NWK_SEC_MATERIAL_TABLE, 0, b, 12) != ESP_OK)
        ZB_LOGW(TAG, "restore: frame counter write failed");
    memset(b + 4, 0xFF, 8);
    if (e == ESP_OK)
        nv_write_ex(ZCD_NV_EX_NWK_SEC_MATERIAL_TABLE, 1, b, 12);
    ZB_LOGW(TAG, "restore: NIB set to channel %u pan %04x ext %016llx: %s", n->channel, n->pan_id,
            (unsigned long long)n->ext_pan_id, e == ESP_OK ? "ok" : "failed");
    return e;
}

static esp_err_t set_channel(uint8_t ch)
{
    if (z.product == 0)
        return ESP_OK;
    uint8_t d[5] = {1};
    mt_put32(d + 1, 1UL << ch);
    esp_err_t e = sreq_st(MT_APP_CNF_BDB_SET_CHANNEL, d, 5);
    d[0] = 0;
    mt_put32(d + 1, 0);
    if (e == ESP_OK)
        e = sreq_st(MT_APP_CNF_BDB_SET_CHANNEL, d, 5);
    return e;
}

static esp_err_t zs_start(const zb_network_cfg_t *n)
{
    uint8_t ch = 0;
    uint16_t pan = 0;
    uint64_t ext = 0;
    bool have = read_nib(&ch, &pan, &ext);
    bool match = have && !n->reset_nwk && (!n->channel || ch == n->channel) && (!n->pan_id || pan == n->pan_id) &&
                 (!n->ext_pan_id || ext == n->ext_pan_id);
    if (have)
        ZB_LOGI(TAG, "existing network: channel %u pan %04x ext %016llx -> %s", ch, pan, (unsigned long long)ext, match ? "resume" : "re-form");
    bool formed = false;
    if (!n->pan_id && !n->ext_pan_id && !n->reset_nwk && !have) {
        ZB_LOGW(TAG, "adopt: radio has no network");
        return ESP_ERR_NOT_FOUND;
    }
    if (!match) {
        if (commission(n) != ESP_OK)
            return ESP_FAIL;
        formed = true;
    }
    uint8_t zdo_cb = 1;
    if (!formed)
        nv_write(ZCD_NV_ZDO_DIRECT_CB, &zdo_cb, 1);
    if (set_channel(formed ? n->channel : ch) != ESP_OK)
        ZB_LOGW(TAG, "bdb set channel failed");
    register_endpoints();
    areq_arm(MT_ZDO_STATE_CHANGE_IND, COORD_STARTED);
    uint8_t d[2] = {100, 0};
    mt_frame_t f;
    // after a clearing reset Z-Stack 3.x answers STARTUP_FROM_APP only when formation is done (seconds)
    esp_err_t e = sreq_to(MT_ZDO_STARTUP_FROM_APP, d, 2, &f, formed ? 30000 : 10000);
    if (e == ESP_OK)
        ZB_LOGI(TAG, "startup from app: %u (0 restored, 1 new, 2 leave)", f.len ? f.data[0] : 0xFF);
    else if (e != ESP_ERR_TIMEOUT) {
        z.areq_want = 0;
        return e;
    }
    bool up = z.dev_state == COORD_STARTED || areq_wait(formed ? 20000 : 10000);
    if (!up && formed) { // Z-Stack 3.x: explicit BDB formation
        uint8_t mode = 0x04;
        areq_arm(MT_ZDO_STATE_CHANGE_IND, COORD_STARTED);
        sreq_st(MT_APP_CNF_BDB_START_COMMISSIONING, &mode, 1);
        up = areq_wait(30000);
    }
    if (!up) {
        ZB_LOGE(TAG, "coordinator did not start (state %u)", z.dev_state);
        return ESP_ERR_TIMEOUT;
    }
    z.dev_state = COORD_STARTED;
    if (formed) { // temporary network is up: patch params, restart and resume (homed restore flow)
        if (restore_params(n) != ESP_OK)
            return ESP_FAIL;
        soft_reset();
        z.dev_state = 0;
        zb_network_cfg_t r = *n;
        r.reset_nwk = false;
        return zs_start(&r);
    }
    if (!read_nib(&z.info.channel, &z.info.pan_id, &ext) || z.info.pan_id == 0xFFFF || !z.info.channel) {
        // NIB is written lazily after formation: report the requested params
        z.info.channel = formed ? n->channel : ch;
        z.info.pan_id = formed ? n->pan_id : pan;
        ext = formed ? n->ext_pan_id : ext;
    }
    // refresh ieee (may change after clear) + state
    if (sreq(MT_UTIL_GET_DEVICE_INFO, NULL, 0, &f) == ESP_OK && f.len >= 9 && !f.data[0])
        z.info.ieee = mt_le64(f.data + 1);
    z.info.ext_pan_id = ext;
    uint8_t ki[17], kl = sizeof(ki);
    if (nv_read(ZCD_NV_NWK_ACTIVE_KEY_INFO, 0, ki, &kl) == ESP_OK && kl >= 17)
        memcpy(z.info.net_key, ki + 1, 16);
    z.info.up = true;
    ZB_LOGI(TAG, "network up: channel %u pan %04x ext %016llx", z.info.channel, z.info.pan_id, (unsigned long long)ext);
    zb_evt_t ev = {.type = ZB_EVT_NET_UP, .ieee = ext, .nwk = z.info.pan_id, .status = formed};
    post(&ev);
    return ESP_OK;
}

static esp_err_t zs_permit(uint8_t seconds, uint16_t nwk)
{
    uint8_t d[5];
    bool bcast = nwk == 0xFFFC || nwk == 0xFFFF;
    d[0] = bcast ? 0x0F : 0x02;
    mt_put16(d + 1, bcast ? 0xFFFC : nwk);
    d[3] = seconds;
    d[4] = 0;
    esp_err_t e = sreq_st(MT_ZDO_MGMT_PERMIT_JOIN_REQ, d, 5);
    if (e == ESP_OK && bcast) { // also open the coordinator itself
        d[0] = 0x02;
        mt_put16(d + 1, 0x0000);
        sreq_st(MT_ZDO_MGMT_PERMIT_JOIN_REQ, d, 5);
    }
    return e;
}

static esp_err_t zs_send_aps(const zb_aps_tx_t *tx)
{
    uint8_t d[MT_MAX_DATA];
    if (tx->len > MT_MAX_DATA - 20)
        return ESP_ERR_INVALID_SIZE;
    uint8_t *p = d;
    if (tx->group) { // AF_DATA_REQUEST_EXT, addr mode group
        *p++ = 0x01;
        p = mt_put64(p, tx->dst_nwk);
        *p++ = 0xFF;
        p = mt_put16(p, 0); // pan
        *p++ = tx->src_ep ? tx->src_ep : ZB_EP_HA;
        p = mt_put16(p, tx->cluster);
        *p++ = tx->tsn;
        *p++ = 0;
        *p++ = tx->radius ? tx->radius : 0x0F;
        p = mt_put16(p, tx->len);
        memcpy(p, tx->data, tx->len);
        return sreq_st(MT_AF_DATA_REQUEST_EXT, d, (p - d) + tx->len);
    }
    p = mt_put16(p, tx->dst_nwk);
    *p++ = tx->dst_ep;
    *p++ = tx->src_ep ? tx->src_ep : ZB_EP_HA;
    p = mt_put16(p, tx->cluster);
    *p++ = tx->tsn;
    *p++ = 0x20; // discover route
    *p++ = tx->radius ? tx->radius : 0x0F;
    *p++ = (uint8_t)tx->len;
    memcpy(p, tx->data, tx->len);
    return sreq_st(MT_AF_DATA_REQUEST, d, (p - d) + tx->len);
}

static esp_err_t zs_send_zdo(uint16_t dst, uint16_t cluster, const uint8_t *data, uint16_t len)
{
    if (dst == 0x0000 && len == 1 && cluster >= 0x0031 && cluster <= 0x0033) { // own tables: MT ZDO_MGMT_{LQI,RTG,BIND}_REQ
        uint8_t m[3] = {0, 0, data[0]};
        return sreq_st(0x2500 | cluster, m, 3); // 0x2531/0x2532/0x2533, answer via ZDO_MSG_CB_INCOMING
    }
    uint8_t pl[MT_MAX_DATA];
    if (len + 1 > MT_MAX_DATA - 12)
        return ESP_ERR_INVALID_SIZE;
    pl[0] = ++z.zdo_tsn;
    memcpy(pl + 1, data, len);
    uint16_t tl = len + 1;
    uint8_t d[MT_MAX_DATA], *p = d; // AF_DATA_REQUEST to endpoint 0 = ZDO
    p = mt_put16(p, dst);
    *p++ = 0;
    *p++ = 0;
    p = mt_put16(p, cluster);
    *p++ = pl[0];
    *p++ = 0x20;
    *p++ = 0x0F;
    *p++ = (uint8_t)tl;
    memcpy(p, pl, tl);
    return sreq_st(MT_AF_DATA_REQUEST, d, (p - d) + tl);
}

static esp_err_t zs_get_info(zb_adapter_info_t *out)
{
    *out = z.info;
    if (z.tr && z.tr->stats)
        z.tr->stats(&out->tr);
    return ESP_OK;
}

static esp_err_t zs_leave(uint64_t ieee, uint16_t nwk, bool rejoin)
{
    uint8_t d[11], *p = d;
    p = mt_put16(p, nwk);
    p = mt_put64(p, ieee);
    *p++ = rejoin ? 0x01 : 0x00;
    return sreq_st(MT_ZDO_MGMT_LEAVE_REQ, d, p - d);
}

static void zs_deinit(void)
{
    z.rx_run = false;
    for (int i = 0; i < 20 && z.rx_alive; i++)
        zb_sleep(50);
    z.link_up = false;
    if (z.tr)
        z.tr->close();
}

const zb_adapter_ops_t zb_adapter_zstack = {
    .name = "zstack",
    .init = zs_init,
    .reset = zs_reset,
    .start = zs_start,
    .permit_join = zs_permit,
    .send_aps = zs_send_aps,
    .send_zdo = zs_send_zdo,
    .get_info = zs_get_info,
    .leave = zs_leave,
    .deinit = zs_deinit,
};
