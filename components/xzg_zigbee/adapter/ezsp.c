// Silicon Labs EmberZNet NCP (EZSP v8+ over ASH) driver. Contract: docs/ZIGBEE_INTERFACES.md §1.
// Reference: homed-service-zigbee ezsp.cpp (GPL-3): ASH reset/ACK, version negotiation, NCP configuration,
// networkInit / formNetwork / permitJoining, sendUnicast, incomingMessageHandler / messageSentHandler /
// trustCenterJoinHandler / stackStatusHandler. Written from scratch in C; frame formats checked against a
// Dongle-M NCP (EmberZNet 9.1.0, EZSP v19) and a ZB-GW03 (7.4.5.0, EZSP v13).
#include <stdio.h>
#include <string.h>
#include "ash.h"
#include "mt.h"
#define mt_fcs zbprobe_mt_fcs // utils/radio_parse.h declares a static mt_fcs of its own (same function); not used here
#include "utils/radio_parse.h"
#undef mt_fcs
#include "zb_adapter.h"
#include "zb_port.h"
#include "zb_trace.h"
#include "zb_transport.h"

static const char *TAG = "ezsp";

#define SREQ_TIMEOUT 2000
#define FORM_TIMEOUT 30000
#define RESET_TIMEOUT 6000
#define RETRIES 3
#define ZB_EP_HA 1
#define ZB_EP_GP 242
#define STACK_UP 0x90
#define STACK_DOWN 0x91
#define ZDO_DEVICE_ANNCE 0x0013
#define EZSP_CONFIG_PACKET_BUFFER_COUNT 0x01

#define OPT_RETRY 0x0040
#define OPT_ROUTE_DISCOVERY 0x0100
#define OPT_ADDRESS_DISCOVERY 0x1000
#define SEC_TC_USES_HASHED_LINK_KEY 0x0084
#define SEC_HAVE_PRECONFIGURED_KEY 0x0100
#define SEC_HAVE_NETWORK_KEY 0x0200
#define SEC_REQUIRE_ENCRYPTED_KEY 0x0800

static const uint8_t DEFAULT_KEY[16] = {'Z', 'i', 'g', 'B', 'e', 'e', 'A', 'l', 'l', 'i', 'a', 'n', 'c', 'e', '0', '9'};

static struct {
    const zb_transport_t *tr;
    zb_transport_cfg_t cfg;
    char url[96];
    ash_parser_t parser;
    zb_mutex_t *req_mtx;  // one request at a time
    zb_mutex_t *tx_mtx;   // raw writes (requests + ACKs from the rx task)
    zb_sem_t *rsp_sem;
    volatile uint8_t rsp_want; // EZSP sequence of the awaited response
    bool rsp_got;
    ash_frame_t rsp;
    zb_sem_t *evt_sem;    // RSTACK / stack status waiter
    volatile uint8_t stack_status;
    uint8_t ver;          // negotiated EZSP protocol version
    uint8_t seq;          // EZSP frame sequence
    uint8_t frm;          // next ASH frame number we send
    uint8_t ack;          // next ASH frame number expected from the NCP
    bool legacy;          // send the next request in the legacy format (version probe)
    volatile bool rx_run, rx_alive, link_up;
    uint8_t zdo_tsn;
    zb_adapter_info_t info;
    uint32_t rx_frames, tx_frames, nak, crc_err;
} z;

// ---------------------------------------------------------------- low level
static int write_wire(const uint8_t *buf, size_t n)
{
    zb_mutex_lock(z.tx_mtx);
    int w = z.tr->write(buf, n);
    zb_mutex_unlock(z.tx_mtx);
    z.tx_frames++;
    return w == (int)n ? 0 : -1;
}

// ASH control frame (ACK / NAK / RST)
static int send_ctrl(uint8_t ctrl)
{
    uint8_t out[8];
    size_t n = ash_encode(ctrl, NULL, 0, out, sizeof(out));
    return n && write_wire(out, n) == 0 ? 0 : -1;
}

// EZSP request -> response (out may be NULL). Retries on timeout / NAK as the ASH protocol asks.
static esp_err_t req_to(uint16_t id, const uint8_t *d, uint16_t len, ash_frame_t *out, uint32_t to)
{
    if (!z.link_up)
        return ESP_ERR_INVALID_STATE;
    uint8_t body[ASH_MAX_DATA], wire[ASH_WIRE_MAX];
    size_t n = ezsp_frame(z.seq, id, d, len, z.legacy, body);
    z.legacy = false;
    zb_mutex_lock(z.req_mtx);
    esp_err_t e = ESP_FAIL;
    for (int i = 0; i < RETRIES && e != ESP_OK; i++) {
        size_t w = ash_encode((uint8_t)((z.frm << 4) | z.ack | (i ? 0x08 : 0)), body, n, wire, sizeof(wire)); // 0x08 = retransmit
        z.rsp_got = false;
        zb_sem_reset(z.rsp_sem);
        z.rsp_want = z.seq;
        zb_trace_frame('>', id, d, (uint8_t)len);
        if (!w || write_wire(wire, w) != 0)
            break;
        if (!zb_sem_take(z.rsp_sem, to)) {
            e = ESP_ERR_TIMEOUT;
            continue;
        }
        if (z.rsp_got) {
            e = ESP_OK;
            if (out)
                *out = z.rsp;
        } // NAK: send the same frame again
    }
    z.rsp_want = 0xFF;
    if (e == ESP_OK) {
        z.seq = (uint8_t)((z.seq + 1) & 0xFF);
        if (z.seq == 0xFF)
            z.seq = 0; // 0xFF marks callbacks (they carry the sequence of the request that raised them)
        z.frm = (z.frm + 1) & 7;
    }
    zb_mutex_unlock(z.req_mtx);
    if (e == ESP_ERR_TIMEOUT) {
        ZB_LOGW(TAG, "request %04x: no answer", id);
        zb_trace_ev("timeout EZSP %04x (%u ms)", id, (unsigned)to);
    }
    return e;
}

static esp_err_t req(uint16_t id, const uint8_t *d, uint16_t len, ash_frame_t *out)
{
    return req_to(id, d, len, out, SREQ_TIMEOUT);
}

// request whose answer is a status; ESP_FAIL on a non-zero status
static esp_err_t req_st(uint16_t id, const uint8_t *d, uint16_t len, uint32_t to)
{
    ash_frame_t f;
    esp_err_t e = req_to(id, d, len, &f, to);
    if (e == ESP_OK && ezsp_status(&f)) {
        ZB_LOGW(TAG, "request %04x: status 0x%02x", id, ezsp_status(&f));
        return ESP_FAIL;
    }
    return e;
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

// ---------------------------------------------------------------- handlers (rx task)
static void on_handler(const ash_frame_t *f)
{
    const uint8_t *d = f->data + f->off;
    uint8_t n = (uint8_t)(f->len - f->off);
    zb_evt_t e = {0};
    switch (f->id) {
    case EZSP_ID_STACK_STATUS_HANDLER: // status
        if (n < 1)
            break;
        z.stack_status = d[0];
        ZB_LOGI(TAG, "stack status 0x%02x", d[0]);
        if (d[0] == STACK_DOWN && z.info.up) {
            z.info.up = false;
            e.type = ZB_EVT_NET_DOWN;
            post(&e);
        }
        zb_sem_give(z.evt_sem);
        break;
    case EZSP_ID_TRUST_CENTER_JOIN_HANDLER: // nwk2 ieee8 status decision parent2
        if (n < 14)
            break;
        zb_trace_ev("tc join %016llx nwk %04x status %02x decision %02x parent %04x", (unsigned long long)mt_le64(d + 2),
                    mt_le16(d), d[10], d[11], mt_le16(d + 12));
        e.ieee = mt_le64(d + 2);
        e.nwk = mt_le16(d);
        if (d[10] == 0x03) { // EMBER_TRUST_CENTER_JOIN_DEVICE_LEFT
            e.type = ZB_EVT_DEV_LEAVE;
            post(&e);
        } else {
            e.type = ZB_EVT_DEV_ANNCE;
            e.status = 0xFF; // capabilities unknown (trust-center join indication)
            post(&e);
        }
        break;
    case EZSP_ID_MESSAGE_SENT_HANDLER:
        if (z.ver < 14) { // type nwk2 profile2 cluster2 srcEp dstEp options2 group2 seq tag status len
            if (n >= 15) {
                e.type = ZB_EVT_TX_STATUS;
                e.status = d[13];
                e.tsn = d[12];
                e.src_ep = d[7];
                if (d[13])
                    zb_trace_ev("tx error tsn %u ep %u: ezsp 0x%02x", e.tsn, e.src_ep, e.status);
                post(&e);
            }
        } else if (n >= 21) { // v14+: status4 type nwk2 profile2 cluster2 srcEp dstEp options2 group2 seq tag2 len
            e.type = ZB_EVT_TX_STATUS;
            e.status = d[3];
            e.tsn = d[19];
            e.src_ep = d[11];
            if (d[3])
                zb_trace_ev("tx error tsn %u ep %u: ezsp 0x%02x", e.tsn, e.src_ep, e.status);
            post(&e);
        }
        break;
    case EZSP_ID_INCOMING_MESSAGE_HANDLER: {
        const uint8_t *m;
        uint8_t ml;
        if (z.ver < 14) { // type profile2 cluster2 srcEp dstEp options2 group2 seq lqi rssi nwk2 binding addrIdx len
            if (n < 17 || n < 17 + d[16])
                break;
            e.profile = mt_le16(d + 1);
            e.cluster = mt_le16(d + 3);
            e.src_ep = d[5];
            e.dst_ep = d[6];
            e.lqi = d[10];
            e.nwk = mt_le16(d + 12);
            ml = d[16];
            m = d + 17;
        } else { // v14+: type profile2 cluster2 srcEp dstEp options2 group2 seq nwk2 ieee8 binding addrIdx lqi rssi timestamp4 len
            if (n < 27 || n < 27 + d[26])
                break;
            e.profile = mt_le16(d + 1);
            e.cluster = mt_le16(d + 3);
            e.src_ep = d[5];
            e.dst_ep = d[6];
            e.nwk = mt_le16(d + 10);
            e.lqi = d[21];
            if (e.nwk == 0) // our own broadcasts come back as loopback messages
                break;
            ml = d[26];
            m = d + 27;
        }
        if (e.profile == 0) { // ZDO: the message starts with the transaction sequence number
            if (!ml)
                break;
            e.tsn = m[0];
            if (e.cluster == ZDO_DEVICE_ANNCE) { // nwk2 ieee8 capabilities
                if (ml < 12)
                    break;
                e.type = ZB_EVT_DEV_ANNCE;
                e.nwk = mt_le16(m + 1);
                e.ieee = mt_le64(m + 3);
                e.status = m[11];
                zb_trace_ev("annce %016llx nwk %04x cap %02x (%s)", (unsigned long long)e.ieee, e.nwk, e.status,
                            e.status & 2 ? "router" : "end device");
                post(&e);
            } else {
                e.type = ZB_EVT_ZDO_RX;
                zb_trace_ev("zdo rx %04x cl %04x len %u", e.nwk, e.cluster, ml - 1);
                post_data(&e, m + 1, ml - 1);
            }
            break;
        }
        e.type = ZB_EVT_APS_RX;
        e.status = d[0] >= 2 && d[0] <= 5; // 1 = multicast / broadcast addressed
        zb_trace_ev("zcl rx %04x ep %u->%u cl %04x lqi %u %s cmd %02x len %u", e.nwk, e.src_ep, e.dst_ep, e.cluster, e.lqi,
                    ml >= 3 && (m[1] & 1) ? "spec" : "glob", ml >= 3 ? m[1 + ((m[1] & 4) ? 3 : 1) + 1] : 0xFF, ml);
        post_data(&e, m, ml);
        break;
    }
    default:
        ZB_LOGD(TAG, "handler %04x len %u", f->id, n);
        break;
    }
}

static void on_frame(const ash_frame_t *fr, void *arg)
{
    (void)arg;
    if (!ash_is_data(fr->ctrl)) {
        uint8_t c = fr->ctrl & 0xE0;
        if (c == ASH_ACK)
            return;
        if (c == ASH_NAK) { // our last frame arrived damaged: the pending request resends it
            z.nak++;
            if (z.rsp_want != 0xFF)
                zb_sem_give(z.rsp_sem);
        } else if (fr->ctrl == ASH_RSTACK) {
            ZB_LOGW(TAG, "NCP reset (ASH v%u, code 0x%02x)", fr->len ? fr->data[0] : 0, fr->len > 1 ? fr->data[1] : 0);
            z.frm = z.ack = z.seq = 0;
            z.ver = 0;
            zb_sem_give(z.evt_sem);
        } else if (fr->ctrl == ASH_ERROR) { // the NCP stops until reset: restart the adapter like on a lost link
            ZB_LOGW(TAG, "NCP ASH error 0x%02x", fr->len ? fr->data[fr->len - 1] : 0);
            zb_evt_t e = {.type = ZB_EVT_ADAPTER_ERR, .status = 2};
            post(&e);
        }
        return;
    }
    uint8_t frm = ash_frm(fr->ctrl);
    bool fresh = frm == z.ack;
    if (!fresh && !(fr->ctrl & 0x08)) { // out of sequence: NAK with the number we expect
        z.nak++;
        send_ctrl((uint8_t)(ASH_NAK | z.ack));
        return;
    }
    if (fresh)
        z.ack = (uint8_t)((z.ack + 1) & 7);
    send_ctrl((uint8_t)(ASH_ACK | z.ack));
    if (!fresh)
        return; // retransmission of a frame we already took
    if (!ezsp_decode((ash_frame_t *)fr))
        return;
    z.rx_frames++;
    zb_trace_frame('<', fr->id, fr->data + fr->off, (uint8_t)(fr->len - fr->off));
    if (ezsp_is_response(fr) && fr->seq == z.rsp_want && z.rsp_want != 0xFF) {
        z.rsp = *fr;
        z.rsp_got = true;
        z.rsp_want = 0xFF;
        zb_sem_give(z.rsp_sem);
        return;
    }
    on_handler(fr);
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
                ash_parser_reset(&z.parser);
                z.link_up = true;
                ZB_LOGI(TAG, "transport reconnected");
            }
            continue;
        }
        uint32_t ce = z.parser.crc_err;
        int n = z.tr->read(buf, sizeof(buf), 200);
        if (n > 0) {
            ash_parser_feed(&z.parser, buf, (size_t)n, on_frame, NULL);
            if (z.parser.crc_err != ce) { // damaged frame: ask for the retransmission
                z.crc_err += z.parser.crc_err - ce;
                send_ctrl((uint8_t)(ASH_NAK | z.ack));
            }
        } else if (n < 0) {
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

// ---------------------------------------------------------------- reset + identity
// RST -> RSTACK. After it the NCP speaks the legacy format until the version is negotiated again.
static esp_err_t ez_reset(bool hard)
{
    zb_mutex_lock(z.req_mtx);
    esp_err_t e = ESP_ERR_TIMEOUT;
    zb_sem_reset(z.evt_sem);
    z.rsp_want = 0xFF;
    if (hard && z.cfg.hw_reset) {
        z.cfg.hw_reset();
        e = zb_sem_take(z.evt_sem, RESET_TIMEOUT) ? ESP_OK : ESP_ERR_TIMEOUT;
    } else {
        for (int i = 0; i < RETRIES && e != ESP_OK; i++) {
            if (i == 0) {
                uint8_t can[33]; // drop whatever is in the NCP input (XZG probe sequence)
                memset(can, ASH_CANCEL, sizeof(can) - 1);
                can[32] = ASH_FLAG;
                write_wire(can, sizeof(can));
            }
            send_ctrl(ASH_RST);
            e = zb_sem_take(z.evt_sem, RESET_TIMEOUT / RETRIES) ? ESP_OK : ESP_ERR_TIMEOUT;
        }
    }
    z.frm = z.ack = z.seq = 0;
    z.ver = 0;
    z.stack_status = 0;
    zb_mutex_unlock(z.req_mtx);
    ZB_LOGI(TAG, "%s reset: %s", hard ? "hard" : "ash", e == ESP_OK ? "rstack" : "no rstack");
    return e;
}

static void read_eui64(uint64_t *out);

// legacy version probe (understood by every NCP), then negotiate the NCP's version
static esp_err_t negotiate(void)
{
    uint8_t want = 0;
    ash_frame_t f;
    z.legacy = true;
    esp_err_t e = req_to(EZSP_ID_VERSION, &want, 1, &f, SREQ_TIMEOUT);
    if (e != ESP_OK)
        return e;
    const uint8_t *b = f.data + f.off; // protocolVersion stackType stackVersion2 (no status)
    if (f.len - f.off < 4)
        return ESP_FAIL;
    z.ver = b[0];
    if (z.ver < 8) {
        ZB_LOGE(TAG, "EZSP v%u not supported", z.ver);
        return ESP_ERR_NOT_SUPPORTED;
    }
    if ((e = req_to(EZSP_ID_VERSION, &z.ver, 1, &f, SREQ_TIMEOUT)) != ESP_OK)
        return e;
    b = f.data + f.off;
    if (f.len - f.off < 4 || b[0] != z.ver)
        return ESP_FAIL;
    char sv[12]; // "15.15.15.15": keeps "EmberZNet <sv> EZSP v<ver>" inside fw[32]
    ezsp_stack_str((uint16_t)(b[2] | (b[3] << 8)), sv, sizeof(sv));
    snprintf(z.info.name, sizeof(z.info.name), "ezsp");
    snprintf(z.info.fw, sizeof(z.info.fw), "EmberZNet %s EZSP v%u", sv, z.ver);
    ZB_LOGI(TAG, "NCP: %s, stack type %u", z.info.fw, b[1]);
    read_eui64(&z.info.ieee);
    return ESP_OK;
}

// EUI64 of the NCP (the answer carries no status)
static void read_eui64(uint64_t *out)
{
    ash_frame_t f;
    if (req(EZSP_ID_GET_IEEE_ADDRESS, NULL, 0, &f) == ESP_OK && (uint16_t)(f.len - f.off) >= 8)
        *out = mt_le64(f.data + f.off);
}

static void set_config(uint8_t id, uint8_t set_id, uint16_t value)
{
    uint8_t d[3] = {id, (uint8_t)value, (uint8_t)(value >> 8)};
    req_st(set_id, d, 3, SREQ_TIMEOUT);
}

static void set_value(uint8_t id, const uint8_t *value, uint8_t len)
{
    uint8_t d[5] = {id, len};
    memcpy(d + 2, value, len);
    req_st(EZSP_ID_SET_VALUE, d, (uint16_t)(2 + len), SREQ_TIMEOUT);
}

static esp_err_t add_endpoint(uint8_t ep, uint16_t profile, uint16_t device, const uint16_t *in, uint8_t n_in,
                              const uint16_t *out, uint8_t n_out)
{
    uint8_t d[80], *p = d;
    *p++ = ep;
    p = mt_put16(p, profile);
    p = mt_put16(p, device);
    *p++ = 0; // app flags
    *p++ = n_in;
    for (uint8_t i = 0; i < n_in; i++)
        p = mt_put16(p, in[i]);
    *p++ = n_out;
    for (uint8_t i = 0; i < n_out; i++)
        p = mt_put16(p, out[i]);
    return req_st(EZSP_ID_REGISTER_ENDPOINT, d, (uint16_t)(p - d), SREQ_TIMEOUT);
}

// NCP configuration of homed (EZSP::startCoordinator): stack settings, policies, concentrator, endpoints
static void ncp_setup(void)
{
    static const struct { uint8_t id; uint16_t v; } cfg[] = {
        {0x38, 0x005A}, // TC_REJOINS_WELL_KNOWN_KEY_TIMEOUT_S
        {0x19, 0x0002}, // TRUST_CENTER_ADDRESS_CACHE_SIZE
        {0x1D, 0x0032}, // FRAGMENT_DELAY_MS
        {0x22, 0x0002}, // PAN_ID_CONFLICT_REPORT_THRESHOLD
        {0x12, 0x1E00}, // INDIRECT_TRANSMISSION_TIMEOUT
        {0x13, 0x000E}, // END_DEVICE_POLL_TIMEOUT
        {0x0D, 0x0005}, // SECURITY_LEVEL
        {0x0C, 0x0002}, // STACK_PROFILE
        {0x1C, 0x0001}, // FRAGMENT_WINDOW_SIZE
        {0x34, 0x0010}, // RETRY_QUEUE_SIZE
    };
    static const struct { uint8_t id; uint16_t v; } pol[] = {
        {0x01, 0x0012}, // BINDING_MODIFICATION_POLICY
        {0x06, 0x0060}, // APP_KEY_REQUEST
        {0x05, 0x0051}, // TC_KEY_REQUEST
        {0x00, 0x0003}, // TRUST_CENTER
    };
    for (size_t i = 0; i < sizeof(cfg) / sizeof(cfg[0]); i++)
        set_config(cfg[i].id, EZSP_ID_SET_CONFIGURATION_VALUE, cfg[i].v);
    if (z.ver < 12)
        set_config(EZSP_CONFIG_PACKET_BUFFER_COUNT, EZSP_ID_SET_CONFIGURATION_VALUE, 0x00FF);
    for (size_t i = 0; i < sizeof(pol) / sizeof(pol[0]); i++)
        set_config(pol[i].id, EZSP_ID_SET_POLICY, pol[i].v);
    const uint8_t v3[] = {0x03}, v52[] = {0x52, 0x00}, v0[] = {0x00}, v2710[] = {0x10, 0x27};
    set_value(0x3F, v3, 1);    // END_DEVICE_KEEP_ALIVE_SUPPORT_MODE
    set_value(0x05, v52, 2);   // MAXIMUM_INCOMING_TRANSFER_SIZE
    set_value(0x06, v52, 2);   // MAXIMUM_OUTGOING_TRANSFER_SIZE
    set_value(0x15, v0, 1);    // CCA_THRESHOLD
    set_value(0x43, v2710, 2); // TRANSIENT_DEVICE_TIMEOUT
    uint8_t conc[] = {0x01, 0xF9, 0xFF, 5, 0, 60, 0, 3, 1, 0}; // HIGH_RAM concentrator (homed values)
    req_st(EZSP_ID_SET_CONCENTRATOR, conc, sizeof(conc), SREQ_TIMEOUT);
    const uint8_t one = 1;
    req_st(EZSP_ID_SET_SOURCE_ROUTE_DISCOVERY_MODE, &one, 1, SREQ_TIMEOUT);
    // ep 1: HA gateway; in: basic, identify, time, ota, 0x0501; out: common client clusters (as zstack.c)
    static const uint16_t in[] = {0x0000, 0x0003, 0x000A, 0x0019, 0x0501};
    static const uint16_t out[] = {0x0000, 0x0001, 0x0003, 0x0004, 0x0005, 0x0006, 0x0008, 0x0020, 0x0101, 0x0102, 0x0201,
                                   0x0300, 0x0400, 0x0402, 0x0405, 0x0406, 0x0500, 0x0702, 0x0B04};
    if (add_endpoint(ZB_EP_HA, 0x0104, 0x0005, in, sizeof(in) / 2, out, sizeof(out) / 2) != ESP_OK)
        ZB_LOGW(TAG, "endpoint 1 not registered");
    static const uint16_t gp = 0x0021;
    add_endpoint(ZB_EP_GP, 0xA1E0, 0x0061, &gp, 1, &gp, 1); // green power proxy
    mt_put16(conc, 0x1049);                                 // Silicon Labs
    req_st(EZSP_ID_SET_MANUFACTURER_CODE, conc, 2, SREQ_TIMEOUT);
}

// ---------------------------------------------------------------- ops
static esp_err_t ez_send_zdo(uint16_t dst, uint16_t cluster, const uint8_t *data, uint16_t len);

static esp_err_t ez_init(const zb_transport_cfg_t *t)
{
    zb_mutex_t *m1 = z.req_mtx, *m2 = z.tx_mtx; // re-init after a failed start: keep the OS objects
    zb_sem_t *s1 = z.rsp_sem, *s2 = z.evt_sem;
    zb_transport_stats_t tr = z.info.tr;
    memset(&z, 0, sizeof(z));
    z.req_mtx = m1 ? m1 : zb_mutex_new();
    z.tx_mtx = m2 ? m2 : zb_mutex_new();
    z.rsp_sem = s1 ? s1 : zb_sem_new();
    z.evt_sem = s2 ? s2 : zb_sem_new();
    z.info.tr = tr;
    z.rsp_want = 0xFF;
    z.cfg = *t;
    snprintf(z.url, sizeof(z.url), "%s", t->url ? t->url : "");
    z.cfg.url = z.url;
    z.tr = zb_transport_for(&z.cfg);
    if (!z.tr)
        return ESP_ERR_NOT_SUPPORTED;
    ash_parser_reset(&z.parser);
    esp_err_t e = z.tr->open(&z.cfg);
    if (e != ESP_OK)
        return e;
    z.link_up = true;
    z.rx_run = true;
    if (!zb_task("zb_rx", rx_task, NULL, 4096, 6))
        return ESP_ERR_NO_MEM;
    e = ez_reset(true);
    if (e == ESP_OK)
        e = negotiate();
    if (e != ESP_OK) {
        ZB_LOGE(TAG, "adapter does not answer (reset/version)");
        return e;
    }
    ncp_setup();
    return ESP_OK;
}

static esp_err_t read_key(uint8_t *key)
{
    ash_frame_t f;
    uint8_t k3 = 3, ex[18] = {1}; // key type NETWORK (v13-) / index of the network key slot
    esp_err_t e = z.ver < 13 ? req(EZSP_ID_GET_KEY, &k3, 1, &f) : req(EZSP_ID_EXPORT_KEY, ex, sizeof(ex), &f);
    if (e != ESP_OK)
        return e;
    // v13 answers the key before the status, v14+ status (4) then key (as homed reads it)
    const uint8_t *b = z.ver == 13 ? f.data + f.off : ezsp_body(&f, z.ver);
    if (ezsp_status(&f) != 0 || (long)(f.data + f.len - b) < 16)
        return ESP_FAIL;
    memcpy(key, b, 16);
    return ESP_OK;
}

// network parameters + key the NCP holds. have = the NCP is the coordinator of a network.
static bool read_net(uint8_t *ch, uint16_t *pan, uint64_t *ext, uint8_t *key)
{
    ash_frame_t f;
    uint8_t opts[2] = {0, 0};
    esp_err_t e = req_st(EZSP_ID_NETWORK_INIT, opts, z.ver < 14 ? 0 : 2, SREQ_TIMEOUT);
    if (e == ESP_ERR_TIMEOUT)
        return false;
    if (e == ESP_OK) { // v13 and older report the result asynchronously
        for (int i = 0; i < 20 && !z.stack_status; i++)
            zb_sleep(50);
        z.stack_status = 0;
    }
    if (req(EZSP_ID_GET_NETWORK_PARAMETERS, NULL, 0, &f) != ESP_OK)
        return false;
    const uint8_t *b = ezsp_body(&f, z.ver); // nodeType extPan8 pan2 txPower channel joinMethod nwkManagerId2 nwkUpdateId channelList4
    if (ezsp_status(&f) != 0 || ezsp_body_len(&f, z.ver) < 16 || b[0] != 1) // 1 = EMBER_COORDINATOR
        return false;
    *ext = mt_le64(b + 1);
    *pan = mt_le16(b + 9);
    *ch = b[12];
    read_key(key);
    return true;
}

// new network as homed EZSP::startNetwork: security state, then form on the given channel
static esp_err_t form_net(const zb_network_cfg_t *n)
{
    ash_frame_t f;
    uint8_t d[48], opts[2] = {0, 0};
    uint16_t sec = (uint16_t)(SEC_TC_USES_HASHED_LINK_KEY | SEC_REQUIRE_ENCRYPTED_KEY | SEC_HAVE_PRECONFIGURED_KEY |
                              SEC_HAVE_NETWORK_KEY);
    ZB_LOGW(TAG, "forming new network: channel %u pan %04x", n->channel, n->pan_id);
    if (req(EZSP_ID_NETWORK_STATUS, NULL, 0, &f) == ESP_OK && ezsp_status(&f) == 0x02) { // 0x02 = joined
        req_st(EZSP_ID_LEAVE_NETWORK, opts, z.ver < 14 ? 0 : 1, SREQ_TIMEOUT);
        zb_sleep(200);
    }
    req_st(EZSP_ID_CLEAR_KEY_TABLE, NULL, 0, SREQ_TIMEOUT);
    req(EZSP_ID_CLEAR_TRANSIENT_LINK_KEYS, NULL, 0, &f);
    d[0] = (uint8_t)sec;
    d[1] = (uint8_t)(sec >> 8);
    for (int i = 0; i < 16; i += 4)
        mt_put32(d + 2 + i, zb_rand()); // random link key (homed)
    memcpy(d + 18, n->net_key, 16);
    memset(d + 34, 0, 9); // key sequence 0, trust center address = 0 (ours)
    esp_err_t e = req_st(EZSP_ID_SET_INITIAL_SECURITY_STATE, d, 43, SREQ_TIMEOUT);
    if (e != ESP_OK)
        return e;
    // extendedPanId8 panId2 txPower channel joinMethod networkManagerId2 networkUpdateId channelList4
    mt_put64(d, n->ext_pan_id);
    mt_put16(d + 8, n->pan_id);
    d[10] = 0;
    d[11] = n->channel;
    d[12] = 0;
    mt_put16(d + 13, 0);
    d[15] = 0;
    mt_put32(d + 16, 1UL << n->channel);
    e = req_st(EZSP_ID_FORM_NETWORK, d, 20, FORM_TIMEOUT);
    const uint8_t on[] = {0x01};
    set_value(0x07, on, 1); // STACK_TOKEN_WRITING: keep the new network across resets (homed)
    return e;
}

static esp_err_t ez_start(const zb_network_cfg_t *n)
{
    uint8_t ch = 0, key[16] = {0};
    uint16_t pan = 0;
    uint64_t ext = 0;
    bool have = read_net(&ch, &pan, &ext, key);
    bool adopt = !n->pan_id && !n->ext_pan_id && !n->reset_nwk;
    bool match = have && !adopt && (!n->channel || ch == n->channel) && (!n->pan_id || pan == n->pan_id) &&
                 (!n->ext_pan_id || ext == n->ext_pan_id);
    if (have)
        ZB_LOGI(TAG, "existing network: channel %u pan %04x ext %016llx -> %s", ch, pan, (unsigned long long)ext,
                adopt ? "adopt" : match ? "resume" : "re-form");
    if (adopt && !have) {
        ZB_LOGW(TAG, "adopt: NCP has no network");
        return ESP_ERR_NOT_FOUND;
    }
    if (!adopt && !match) {
        if (form_net(n) != ESP_OK)
            return ESP_FAIL;
        ch = n->channel;
        pan = n->pan_id;
        ext = n->ext_pan_id;
        memcpy(key, n->net_key, 16);
    }
    read_eui64(&z.info.ieee);
    z.info.channel = ch;
    z.info.pan_id = pan;
    z.info.ext_pan_id = ext;
    memcpy(z.info.net_key, key, 16);
    z.info.tx_power = 0;
    z.info.up = true;
    ZB_LOGI(TAG, "network up: channel %u pan %04x ext %016llx", ch, pan, (unsigned long long)ext);
    zb_evt_t ev = {.type = ZB_EVT_NET_UP, .ieee = ext, .nwk = pan, .status = !match && !adopt};
    post(&ev);
    return ESP_OK;
}

static esp_err_t ez_permit(uint8_t seconds, uint16_t nwk)
{
    if (seconds) { // devices without our link key join with the well-known ZigBeeAlliance09 key
        uint8_t d[25];
        memset(d, 0xFF, 8);
        memcpy(d + 8, DEFAULT_KEY, 16);
        esp_err_t e = z.ver < 13 ? req_st(EZSP_ID_ADD_TRANSIENT_LINK_KEY, d, 24, SREQ_TIMEOUT)
                                 : req_st(EZSP_ID_IMPORT_TRANSIENT_KEY, d, z.ver == 13 ? 25 : 24, SREQ_TIMEOUT);
        if (e != ESP_OK)
            return e;
        uint8_t pol[3] = {0x00, 0x03, 0x00}; // TRUST_CENTER policy, re-applied on every enable (homed permitJoin)
        if ((e = req_st(EZSP_ID_SET_POLICY, pol, 3, SREQ_TIMEOUT)) != ESP_OK)
            return e;
    }
    esp_err_t e = req_st(EZSP_ID_PERMIT_JOINING, &seconds, 1, SREQ_TIMEOUT);
    if (e == ESP_OK && nwk && nwk != 0xFFFC && nwk != 0xFFFF) { // one router: forward the permit request
        uint8_t p[2] = {seconds, 0};
        e = ez_send_zdo(nwk, 0x0036, p, 2);
    }
    return e;
}

static esp_err_t send_uni(const zb_aps_tx_t *tx, uint16_t nwk, uint8_t dst_ep, uint16_t profile, uint16_t options)
{
    uint8_t d[ASH_MAX_DATA], *p = d;
    if (tx->len > sizeof(d) - 24)
        return ESP_ERR_INVALID_SIZE;
    *p++ = 0; // EMBER_OUTGOING_DIRECT
    p = mt_put16(p, nwk);
    p = mt_put16(p, profile);
    p = mt_put16(p, tx->cluster);
    *p++ = tx->src_ep ? tx->src_ep : ZB_EP_HA;
    *p++ = dst_ep;
    p = mt_put16(p, options);
    p = mt_put16(p, 0); // group
    *p++ = tx->tsn;
    if (z.ver >= 14)
        p = mt_put16(p, tx->tsn); // tag (16 bit)
    else
        *p++ = tx->tsn;
    *p++ = (uint8_t)tx->len;
    memcpy(p, tx->data, tx->len);
    return req_st(EZSP_ID_SEND_UNICAST, d, (uint16_t)(p - d + tx->len), SREQ_TIMEOUT);
}

static esp_err_t ez_send_aps(const zb_aps_tx_t *tx)
{
    uint16_t opt = (uint16_t)(OPT_RETRY | OPT_ROUTE_DISCOVERY | OPT_ADDRESS_DISCOVERY);
    if (!tx->group)
        return send_uni(tx, tx->dst_nwk, tx->dst_ep, tx->profile, opt);
    uint8_t d[ASH_MAX_DATA], *p = d; // sendMulticast
    if (tx->len > sizeof(d) - 24)
        return ESP_ERR_INVALID_SIZE;
    p = mt_put16(p, tx->profile);
    p = mt_put16(p, tx->cluster);
    *p++ = tx->src_ep ? tx->src_ep : ZB_EP_HA;
    *p++ = tx->dst_ep;
    p = mt_put16(p, opt & ~OPT_RETRY);
    p = mt_put16(p, tx->dst_nwk);
    *p++ = tx->tsn;
    *p++ = 0; // hops
    if (z.ver >= 14) {
        p = mt_put16(p, 0xFFFE); // broadcast address
        p = mt_put16(p, 0);      // alias
        *p++ = 0;                // network sequence
        p = mt_put16(p, tx->tsn);
    } else {
        *p++ = 7; // radius
        *p++ = tx->tsn;
    }
    *p++ = (uint8_t)tx->len;
    memcpy(p, tx->data, tx->len);
    return req_st(EZSP_ID_SEND_MULTICAST, d, (uint16_t)(p - d + tx->len), SREQ_TIMEOUT);
}

// ZDO request to a device: AF message to endpoint 0, payload = TSN + data (as zstack.c)
static esp_err_t ez_send_zdo(uint16_t dst, uint16_t cluster, const uint8_t *data, uint16_t len)
{
    if (dst == 0x0000) // own tables: ZStack answers through MT, the NCP has no local loop
        return ESP_ERR_NOT_SUPPORTED;
    if (len > ASH_MAX_DATA - 40)
        return ESP_ERR_INVALID_SIZE;
    uint8_t pl[ASH_MAX_DATA];
    pl[0] = ++z.zdo_tsn;
    memcpy(pl + 1, data, len);
    zb_aps_tx_t tx = {.dst_nwk = dst, .dst_ep = 0, .src_ep = 0, .profile = 0, .cluster = cluster, .data = pl,
                      .len = (uint16_t)(len + 1), .tsn = pl[0]};
    return send_uni(&tx, dst, 0, 0, (uint16_t)(OPT_RETRY | OPT_ROUTE_DISCOVERY));
}

static esp_err_t ez_get_info(zb_adapter_info_t *out)
{
    *out = z.info;
    if (z.tr && z.tr->stats)
        z.tr->stats(&out->tr);
    return ESP_OK;
}

static esp_err_t ez_leave(uint64_t ieee, uint16_t nwk, bool rejoin)
{
    uint8_t d[10], *p = d;
    p = mt_put64(p, ieee);
    *p++ = rejoin ? 0x01 : 0x00; // rejoin flag of Mgmt_Leave_req
    return ez_send_zdo(nwk, 0x0034, d, 9);
}

static void ez_deinit(void)
{
    z.rx_run = false;
    for (int i = 0; i < 20 && z.rx_alive; i++)
        zb_sleep(50);
    z.link_up = false;
    z.info.up = false;
    if (z.tr)
        z.tr->close();
}

const zb_adapter_ops_t zb_adapter_ezsp = {
    .name = "ezsp",
    .init = ez_init,
    .reset = ez_reset,
    .start = ez_start,
    .permit_join = ez_permit,
    .send_aps = ez_send_aps,
    .send_zdo = ez_send_zdo,
    .get_info = ez_get_info,
    .leave = ez_leave,
    .deinit = ez_deinit,
};
