// TI CC26xx/CC13xx/CC2538/CC26x4 chip model through the ROM serial bootloader (cc2538-bsl protocol).
// Port of XZG-MT web-page/src/tools/ti.ts: sync(), chipId(), memRead()/memRead32(), readDeviceInfo(),
// readM33DeviceInfo(), getChipDescription(). The caller owns the UART (uarts_probe_begin).
#include "zbprobe.h"
#include "uarts.h"
#include "zb_ctl.h"
#include "utils/radio_parse.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>

static const char *TAG = "zb_bsl";

#define BSL_ACK 0xCC
#define BSL_NACK 0x33
#define BSL_CMD_GET_CHIP_ID 0x28
#define BSL_CMD_GET_STATUS 0x23
#define BSL_CMD_MEMORY_READ 0x2A
#define BSL_STATUS_SUCCESS 0x40

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static int rd_byte(int idx, int64_t deadline)
{
    while (now_ms() < deadline)
    {
        uint8_t b;
        if (uarts_probe_read(idx, &b, 1, 20) == 1)
        {
            return b;
        }
    }
    return -1;
}

// ACK = 0xCC, NACK = 0x33 (optionally 0x00-prefixed); other bytes are skipped.
static int wait_ack(int idx, int timeout_ms)
{
    int64_t dl = now_ms() + timeout_ms;
    int b;
    while ((b = rd_byte(idx, dl)) >= 0)
    {
        if (b == BSL_ACK) { return 1; }
        if (b == BSL_NACK) { return 0; }
    }
    return -1;
}

// [size][checksum][data...]; ACKed with 00 CC when the checksum matches. Returns data length or -1.
static int recv_packet(int idx, uint8_t *out, size_t max, int timeout_ms)
{
    int64_t dl = now_ms() + timeout_ms;
    int size;
    do
    {
        size = rd_byte(idx, dl);
    } while (size == 0); // leading zero padding
    int chk = rd_byte(idx, dl);
    if (size < 2 || chk < 0)
    {
        return -1;
    }
    int n = size - 2;
    uint8_t tmp[64];
    if (n > (int)sizeof(tmp))
    {
        return -1;
    }
    for (int i = 0; i < n; i++)
    {
        int b = rd_byte(idx, dl);
        if (b < 0) { return -1; }
        tmp[i] = (uint8_t)b;
    }
    if (bsl_checksum(tmp, n) != (uint8_t)chk)
    {
        return -1;
    }
    static const uint8_t ack[2] = {0x00, BSL_ACK};
    uarts_probe_write(idx, ack, 2);
    int c = n > (int)max ? (int)max : n;
    memcpy(out, tmp, c);
    return c;
}

static int send_cmd(int idx, const uint8_t *content, size_t n, uint8_t *pkt, size_t max)
{
    uint8_t f[16];
    if (n + 2 > sizeof(f))
    {
        return -1;
    }
    f[0] = (uint8_t)(n + 2);
    f[1] = bsl_checksum(content, n);
    memcpy(f + 2, content, n);
    if (uarts_probe_write(idx, f, n + 2) < 0 || wait_ack(idx, 2000) != 1)
    {
        return -1;
    }
    return pkt ? recv_packet(idx, pkt, max, 1500) : 0;
}

static bool status_ok(int idx)
{
    uint8_t c = BSL_CMD_GET_STATUS, st[4];
    return send_cmd(idx, &c, 1, st, sizeof(st)) >= 1 && st[0] == BSL_STATUS_SUCCESS;
}

// CC26xx: addr(BE) + width code 1 (32 bit) + count 1; CC2538: addr(BE) + width 4 bytes.
static bool mem_read32(int idx, uint32_t addr, bool cc2538, uint8_t out[4])
{
    uint8_t c[7] = {BSL_CMD_MEMORY_READ, addr >> 24, addr >> 16, addr >> 8, addr, 0, 0};
    size_t n = 7;
    if (cc2538)
    {
        c[5] = 4;
        n = 6;
    }
    else
    {
        c[5] = 1;
        c[6] = 1;
    }
    uint8_t p[8];
    int r = send_cmd(idx, c, n, p, sizeof(p));
    if (r < 4 || !status_ok(idx))
    {
        return false;
    }
    memcpy(out, p, 4);
    return true;
}

static void fmt_ieee(const uint8_t *b, bool reverse, char *out, size_t size)
{
    if (!out || size < 24) { return; }
    char *o = out;
    for (int i = 0; i < 8; i++)
    {
        o += sprintf(o, i ? ":%02X" : "%02X", b[reverse ? 7 - i : i]);
    }
}

static bool identify(int idx, char *model, size_t msize, char *ieee, size_t isize)
{
    static const uint8_t sync[2] = {0x55, 0x55};
    uarts_probe_write(idx, sync, 2);
    if (wait_ack(idx, 2500) != 1)
    {
        ESP_LOGW(TAG, "uart%d: no BSL sync ACK", idx + 1);
        return false;
    }
    uint8_t c = BSL_CMD_GET_CHIP_ID, id[8];
    if (send_cmd(idx, &c, 1, id, sizeof(id)) < 4 || !status_ok(idx))
    {
        ESP_LOGW(TAG, "uart%d: GET_CHIP_ID failed", idx + 1);
        return false;
    }
    ESP_LOGI(TAG, "uart%d: chip id %02x%02x%02x%02x", idx + 1, id[0], id[1], id[2], id[3]);
    uint8_t dev[4], w[4], lo[4], hi[4];
    switch (ti_family(id))
    {
    case TI_FAM_CC2538:
        snprintf(model, msize, "CC2538");
        if (mem_read32(idx, 0x00280028, true, lo) && mem_read32(idx, 0x0028002C, true, hi))
        {
            uint8_t a[8];
            bool oui_first = lo[0] == 0x00 && lo[1] == 0x12 && lo[2] == 0x4b;
            memcpy(a, oui_first ? lo : hi, 4);
            memcpy(a + 4, oui_first ? hi : lo, 4);
            fmt_ieee(a, false, ieee, isize);
        }
        return true;
    case TI_FAM_CC26X4:
        if (!mem_read32(idx, 0x50000800 + 0x318, false, dev) || !mem_read32(idx, 0x50000800 + 0x0a0, false, w))
        {
            return false;
        }
        ti_m33_model(dev, w, model, msize);
        if (mem_read32(idx, 0x50000800 + 0x2f0, false, lo) && mem_read32(idx, 0x50000800 + 0x2f4, false, hi))
        {
            uint8_t a[8];
            memcpy(a, lo, 4);
            memcpy(a + 4, hi, 4);
            fmt_ieee(a, true, ieee, isize);
        }
        return true;
    default:
        if (!mem_read32(idx, 0x50001318, false, dev) || !mem_read32(idx, 0x00057fb4, false, w))
        {
            return false;
        }
        ti_chip_model(id, ti_wafer_id(dev), ti_pg_rev(dev), w[1], model, msize);
        if (mem_read32(idx, 0x500012f0, false, lo) && mem_read32(idx, 0x500012f4, false, hi))
        {
            uint8_t a[8];
            memcpy(a, lo, 4);
            memcpy(a + 4, hi, 4);
            fmt_ieee(a, true, ieee, isize);
        }
        return true;
    }
}

bool ti_bsl_identify(int idx, char *model, size_t msize, char *ieee, size_t isize)
{
    if (!zb_ctl_can_bsl(idx))
    {
        ESP_LOGW(TAG, "uart%d: no rst/bsl lines, chip model unknown", idx + 1);
        return false;
    }
    zb_ctl_busy(idx, true); // manual pin forcing refused for the whole session
    zb_ctl_run(idx, ZB_SEQ_BSL);
    uint8_t junk[32];
    while (uarts_probe_read(idx, junk, sizeof(junk), 5) > 0)
    {
        // drop whatever the app sent while resetting
    }
    char m[40] = "", ie[24] = "";
    bool ok = identify(idx, m, sizeof(m), ie, sizeof(ie));
    zb_ctl_run(idx, ZB_SEQ_RUN); // never leave the chip in the bootloader, also on error
    zb_ctl_busy(idx, false);
    if (ok)
    {
        snprintf(model, msize, "%s", m);
        if (ieee && isize) { snprintf(ieee, isize, "%s", ie); }
        ESP_LOGI(TAG, "uart%d: model %s, ieee %s", idx + 1, m, ie[0] ? ie : "?");
    }
    return ok;
}
