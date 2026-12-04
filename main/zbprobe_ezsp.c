// Silabs EmberZNet NCP identity over ASH + EZSP. Port of XZG-MT web-page/src/tools/sl.ts (EzspAshClient:
// sendResetFrame, writeDataFrame, randomize, stuff/unstuff, parseFrame, handleEzspPayload, initialize,
// readVersion, getEui64) and sl-version-info.ts.
//
// SKELETON: compiled in, NOT tested on hardware (no Silabs device on the test bench). Every failure path
// (no RSTACK, no ACK, no response, CRC error, NCP ERROR frame) ends with ok=false; nothing else changes.
// The caller owns the UART (uarts_probe_begin). Only an ASH RST is sent (no line reset).
#include "zbprobe.h"
#include "uarts.h"
#include "utils/radio_parse.h"
#include "esp_log.h"
#include "esp_timer.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "ezsp";

#define ASH_MAX 140
#define EZSP_ID_VERSION 0x0000
#define EZSP_ID_GET_EUI64 0x0026
#define EZSP_ID_GET_MFG_TOKEN 0x000B
#define EZSP_ID_GET_VALUE 0x00AA
#define EZSP_VALUE_VERSION_INFO 0x11
#define EZSP_MFG_BOARD_NAME 0x02
#define EZSP_MFG_STRING 0x01
#define EZSP_ID_GET_BL_VERSION 0x0091

typedef struct
{
    int idx;
    uint8_t tx_seq;   // our next frmNum
    uint8_t rx_seq;   // next frmNum expected from the NCP (= our ackNum)
    uint8_t ezsp_seq;
    uint8_t proto;    // negotiated EZSP version (frame format: >= 8 extended)
} ezsp_ctx_t;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static void ash_send(ezsp_ctx_t *c, const uint8_t *body, size_t n)
{
    uint8_t out[ASH_MAX * 2 + 4];
    int len = ash_build(body, n, out, sizeof(out));
    if (len > 0)
    {
        uarts_probe_write(c->idx, out, (size_t)len);
    }
}

static void ash_acknak(ezsp_ctx_t *c, uint8_t base)
{
    uint8_t f = (uint8_t)(base | (c->rx_seq & 7)); // ACK 0x80 / NAK 0xA0 + ackNum
    ash_send(c, &f, 1);
}

// One ASH frame (unstuffed, CRC checked and stripped) or -1 on timeout.
static int ash_read_frame(ezsp_ctx_t *c, uint8_t *buf, size_t max, int64_t deadline)
{
    size_t n = 0;
    bool discard = false;
    while (now_ms() < deadline)
    {
        uint8_t b;
        if (uarts_probe_read(c->idx, &b, 1, 20) != 1)
        {
            continue;
        }
        if (b == ASH_XON || b == ASH_XOFF)
        {
            continue;
        }
        if (b == ASH_CANCEL)
        {
            n = 0;
            discard = false;
            continue;
        }
        if (b == ASH_SUBSTITUTE)
        {
            discard = true;
            continue;
        }
        if (b == ASH_FLAG)
        {
            if (!discard && n > 0)
            {
                int r = ash_unstuff_check(buf, n);
                if (r > 0)
                {
                    return r;
                }
                ash_acknak(c, 0xA0);
            }
            n = 0;
            discard = false;
            continue;
        }
        if (!discard)
        {
            if (n < max) { buf[n++] = b; } else { n = 0; discard = true; }
        }
    }
    return -1;
}

static bool ash_reset(ezsp_ctx_t *c, int wait_ms)
{
    uint8_t pre[33];
    memset(pre, ASH_CANCEL, sizeof(pre));
    pre[32] = ASH_FLAG;
    uarts_probe_write(c->idx, pre, sizeof(pre));
    uint8_t rst = 0xC0;
    ash_send(c, &rst, 1);
    uint8_t f[ASH_MAX];
    int64_t dl = now_ms() + wait_ms;
    int n;
    while ((n = ash_read_frame(c, f, sizeof(f), dl)) >= 0)
    {
        if (f[0] == 0xC1 && n >= 3) // RSTACK [C1, version, reset code]
        {
            c->tx_seq = c->rx_seq = 0;
            ESP_LOGI(TAG, "uart%d: RSTACK, ASH v%u, reset code 0x%02x", c->idx + 1, f[1], f[2]);
            return true;
        }
        if (f[0] == 0xC2)
        {
            return false; // ERROR frame
        }
    }
    return false;
}

// Send one EZSP command; returns the response body length (after the frame id) or -1.
static int ezsp_cmd(ezsp_ctx_t *c, uint16_t id, const uint8_t *pl, size_t pn, bool legacy, uint8_t *resp,
                    size_t max, int timeout_ms)
{
    uint8_t body[ASH_MAX];
    size_t hdr = legacy ? 3 : 5;
    if (1 + hdr + pn > sizeof(body))
    {
        return -1;
    }
    uint8_t seq = c->ezsp_seq++;
    uint8_t frm = c->tx_seq;
    c->tx_seq = (c->tx_seq + 1) & 7;
    body[0] = (uint8_t)((frm << 4) | (c->rx_seq & 7)); // DATA: frmNum, reTx 0, ackNum
    body[1] = seq;
    body[2] = 0x00; // frame control low: request
    if (legacy)
    {
        body[3] = (uint8_t)id;
    }
    else
    {
        body[3] = 0x01; // frame control high: extended format (frame format version 1)
        body[4] = (uint8_t)id;
        body[5] = (uint8_t)(id >> 8);
    }
    memcpy(body + 1 + hdr, pl, pn);
    ash_randomize(body + 1, hdr + pn);
    ash_send(c, body, 1 + hdr + pn);

    uint8_t f[ASH_MAX];
    int64_t dl = now_ms() + timeout_ms;
    int n;
    while ((n = ash_read_frame(c, f, sizeof(f), dl)) >= 0)
    {
        uint8_t ctl = f[0];
        if ((ctl & 0x80) != 0)
        {
            if (ctl == 0xC2 || ctl == 0xC1)
            {
                ESP_LOGW(TAG, "uart%d: NCP %s", c->idx + 1, ctl == 0xC2 ? "ERROR" : "reset");
                return -1;
            }
            continue; // ACK / NAK
        }
        uint8_t frm_in = (ctl >> 4) & 7;
        bool retx = (ctl >> 3) & 1;
        if (frm_in == c->rx_seq || retx)
        {
            if (frm_in == c->rx_seq) { c->rx_seq = (c->rx_seq + 1) & 7; }
            ash_acknak(c, 0x80);
        }
        else
        {
            ash_acknak(c, 0xA0);
            continue;
        }
        ash_randomize(f + 1, (size_t)(n - 1));
        uint8_t rseq, fc;
        uint16_t rid;
        int off;
        if (!ezsp_split(f + 1, n - 1, &rseq, &fc, &rid, &off))
        {
            continue;
        }
        if ((fc & 0x10) || !(fc & 0x80) || rseq != seq || rid != id)
        {
            continue; // callback or another response
        }
        int bl = n - 1 - off;
        if (bl > (int)max) { bl = (int)max; }
        memcpy(resp, f + 1 + off, bl);
        return bl;
    }
    return -1;
}

// MFG token as printable text (the NCP pads with 0x00 / 0xFF).
static void mfg_token(ezsp_ctx_t *c, uint8_t id, bool legacy, char *dst, size_t dsz)
{
    uint8_t r[48];
    dst[0] = 0;
    int n = ezsp_cmd(c, EZSP_ID_GET_MFG_TOKEN, &id, 1, legacy, r, sizeof(r), 1500);
    if (n <= 1)
    {
        return;
    }
    int len = r[0] < n - 1 ? r[0] : n - 1;
    int k = 0;
    for (; k < len && k < (int)dsz - 1; k++)
    {
        if (r[1 + k] < 0x20 || r[1 + k] > 0x7e) { break; }
        dst[k] = (char)r[1 + k];
    }
    dst[k] = 0;
}

// version: legacy frame first (understood by every NCP), extended as in XZG-MT as a fallback.
static bool ezsp_version(ezsp_ctx_t *c, uint8_t want, ezsp_info_t *out)
{
    uint8_t r[8];
    int n = ezsp_cmd(c, EZSP_ID_VERSION, &want, 1, true, r, sizeof(r), 2000);
    if (n < 4)
    {
        n = ezsp_cmd(c, EZSP_ID_VERSION, &want, 1, false, r, sizeof(r), 2000);
    }
    if (n < 4)
    {
        return false;
    }
    out->proto = r[0];
    out->stack_type = r[1];
    out->stack_ver = (uint16_t)(r[2] | (r[3] << 8));
    return true;
}

bool ezsp_probe(int idx, ezsp_info_t *out, int *rtt)
{
    memset(out, 0, sizeof(*out));
    out->build = -1;
    ezsp_ctx_t c = {.idx = idx, .proto = 4};
    int64_t t0 = now_ms();
    if (!ash_reset(&c, 4000))
    {
        ESP_LOGW(TAG, "uart%d: no RSTACK (not an EZSP NCP?)", idx + 1);
        return false;
    }
    if (!ezsp_version(&c, 4, out))
    {
        return false;
    }
    if (out->proto != 4)
    {
        uint8_t want = out->proto;
        if (!ezsp_version(&c, want, out) || out->proto != want)
        {
            return false;
        }
    }
    if (rtt) { *rtt = (int)(now_ms() - t0); }
    c.proto = out->proto;
    bool legacy = c.proto < 8;
    uint8_t r[48];
    uint8_t vid = EZSP_VALUE_VERSION_INFO;
    int n = ezsp_cmd(&c, EZSP_ID_GET_VALUE, &vid, 1, legacy, r, sizeof(r), 1500);
    if (n > 0)
    {
        out->build = ezsp_version_info_build(r, n, c.proto);
    }
    if ((n = ezsp_cmd(&c, EZSP_ID_GET_EUI64, NULL, 0, legacy, r, sizeof(r), 1500)) >= 8)
    {
        char *o = out->eui64;
        for (int i = 0; i < 8; i++)
        {
            o += sprintf(o, i ? ":%02X" : "%02X", r[7 - i]); // little-endian on the wire
        }
    }
    mfg_token(&c, EZSP_MFG_BOARD_NAME, legacy, out->board, sizeof(out->board));
    mfg_token(&c, EZSP_MFG_STRING, legacy, out->mfg, sizeof(out->mfg));
    // Bootloader version + platform / micro / phy: the chip family without touching the bootloader.
    out->bl_ver = 0xFFFF;
    if ((n = ezsp_cmd(&c, EZSP_ID_GET_BL_VERSION, NULL, 0, legacy, r, sizeof(r), 1500)) >= 5)
    {
        out->have_bl = true;
        out->bl_ver = (uint16_t)(r[0] | (r[1] << 8));
        out->plat = r[2];
        out->micro = r[3];
        out->phy = r[4];
        if (out->plat == 4 && out->micro >= 20 && out->micro <= 29)
        {
            snprintf(out->chip, sizeof(out->chip), "EFR32MG%u", out->micro); // Zigbee-capable Series 2 (MG21/22/24/26...)
        }
        else if (out->plat == 4)
        {
            snprintf(out->chip, sizeof(out->chip), "EFR32 (micro %u)", out->micro);
        }
    }
    ESP_LOGI(TAG, "uart%d: EZSP v%u, stack type %u, stack 0x%04x build %d", idx + 1, out->proto, out->stack_type,
             out->stack_ver, out->build);
    return true;
}

void ezsp_bl_ver_str(uint16_t v, char *out, size_t size)
{
    if (v == 0xFFFF || v == 0)
    {
        out[0] = 0;
        return;
    }
    snprintf(out, size, "%u.%02u.%02u", (v >> 12) & 0xF, (v >> 8) & 0xF, v & 0xFF);
}

bool ezsp_ping(int idx, int wait_ms)
{
    ezsp_ctx_t c = {.idx = idx, .proto = 4};
    return ash_reset(&c, wait_ms);
}

bool ezsp_bl_menu(int idx, char *ver, size_t vsize)
{
    static const uint8_t cr = '\r';
    uint8_t b[160];
    int n = 0;
    uarts_probe_write(idx, &cr, 1);
    int64_t dl = now_ms() + 700;
    while (now_ms() < dl && n < (int)sizeof(b))
    {
        int r = uarts_probe_read(idx, b + n, sizeof(b) - n, 30);
        if (r > 0) { n += r; }
    }
    static const char key[] = "Bootloader v";
    for (int i = 0; i + (int)sizeof(key) < n; i++)
    {
        if (memcmp(b + i, key, sizeof(key) - 1) == 0)
        {
            int j = i + (int)sizeof(key) - 1, k = 0;
            while (j < n && k < (int)vsize - 1 && ((b[j] >= '0' && b[j] <= '9') || b[j] == '.')) { ver[k++] = (char)b[j++]; }
            ver[k] = 0;
            return true;
        }
    }
    return false;
}
