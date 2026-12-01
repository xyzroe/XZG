// TI Z-Stack ZNP probe (MT SREQ/SRSP) on any bridged UART. The caller owns the UART (uarts_probe_begin).
#include "zbprobe.h"
#include "uarts.h"
#include "utils/radio_parse.h"
#include "esp_timer.h"

#include <string.h>

#define MT_MAX_FRAME 260

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static int znp_request(int idx, uint8_t cmd0, uint8_t cmd1, uint8_t *payload, size_t max, int timeout_ms)
{
    uint8_t f[5] = {0xFE, 0x00, cmd0, cmd1, 0};
    f[4] = mt_fcs(f + 1, 3);
    if (uarts_probe_write(idx, f, sizeof(f)) < 0)
    {
        return -1;
    }
    const uint8_t want0 = (uint8_t)((cmd0 & 0x1f) | 0x60); // SRSP of the same subsystem
    uint8_t buf[MT_MAX_FRAME];
    int len = 0;
    int64_t deadline = now_ms() + timeout_ms;
    while (now_ms() < deadline)
    {
        uint8_t b;
        if (uarts_probe_read(idx, &b, 1, 40) <= 0)
        {
            continue;
        }
        if (len == 0 && b != 0xFE)
        {
            continue; // resync to SOF
        }
        buf[len++] = b;
        if (len >= 5 && len == buf[1] + 5)
        {
            bool good = mt_fcs(buf + 1, len - 2) == buf[len - 1];
            if (good && buf[2] == want0 && buf[3] == cmd1)
            {
                int plen = len - 5 > (int)max ? (int)max : len - 5;
                memcpy(payload, buf + 4, plen);
                return plen;
            }
            len = 0; // other frame (AREQ, bad FCS): keep waiting for ours
        }
        else if (len >= MT_MAX_FRAME)
        {
            len = 0;
        }
    }
    return -1;
}

bool znp_ping(int idx, uint16_t *cap, int *rtt)
{
    uint8_t pl[4];
    int64_t t0 = now_ms();
    int n = znp_request(idx, 0x21, 0x01, pl, sizeof(pl), 700);
    if (n < 0)
    {
        return false;
    }
    if (rtt) { *rtt = (int)(now_ms() - t0); }
    if (cap) { *cap = n >= 2 ? (uint16_t)(pl[0] | (pl[1] << 8)) : (n ? pl[0] : 0); }
    return true;
}

bool znp_version(int idx, znp_version_t *v, int *rtt)
{
    uint8_t pl[16];
    int64_t t0 = now_ms();
    int n = znp_request(idx, 0x21, 0x02, pl, sizeof(pl), 700);
    if (n < 0)
    {
        return false;
    }
    if (rtt) { *rtt = (int)(now_ms() - t0); }
    return znp_parse_version(pl, n, v);
}
