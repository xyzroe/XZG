#include "zbprobe.h"
#include "uarts.h"
#include "cJSON.h"
#include "esp_timer.h"

#include <string.h>

#define PROBE_UART_IDX 0
#define PROBE_TIMEOUT_MS 700
#define MT_MAX_FRAME 260

// MT SREQ frames: [0xFE][len][cmd0][cmd1][payload][fcs], fcs = XOR of bytes 1..len+2
static void mt_frame(uint8_t *out, uint8_t cmd0, uint8_t cmd1)
{
    out[0] = 0xFE;
    out[1] = 0;
    out[2] = cmd0;
    out[3] = cmd1;
    out[4] = (uint8_t)(out[1] ^ out[2] ^ out[3]);
}

static int mt_send(uint8_t cmd0, uint8_t cmd1)
{
    uint8_t f[5];
    mt_frame(f, cmd0, cmd1);
    return uarts_probe_write(PROBE_UART_IDX, f, sizeof(f));
}

// Read bytes until a complete SRSP frame is assembled or timeout. Returns payload length or -1.
static int mt_recv(uint8_t *payload, size_t max, uint8_t expect_cmd0, uint8_t expect_cmd1)
{
    uint8_t buf[MT_MAX_FRAME];
    int len = 0;
    uint8_t cmd0 = 0, cmd1 = 0;
    int64_t deadline = esp_timer_get_time() + PROBE_TIMEOUT_MS * 1000;
    while (esp_timer_get_time() < deadline)
    {
        uint8_t b;
        int n = uarts_probe_read(PROBE_UART_IDX, &b, 1, 40);
        if (n <= 0)
        {
            continue;
        }
        if (len == 0 && b != 0xFE)
        {
            continue; // resync to SOF
        }
        buf[len++] = b;
        if (len == 4)
        {
            cmd0 = buf[2];
            cmd1 = buf[3];
        }
        else if (len >= 5 && len == buf[1] + 5)
        {
            uint8_t fcs = 0;
            for (int i = 1; i <= len - 2; i++)
            {
                fcs ^= buf[i];
            }
            if (fcs != buf[len - 1] || cmd0 != expect_cmd0 || cmd1 != expect_cmd1)
            {
                return -1;
            }
            int plen = len - 5;
            if (plen > (int)max)
            {
                plen = (int)max;
            }
            memcpy(payload, buf + 4, plen);
            return plen;
        }
    }
    return -1;
}

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

cJSON *zb_probe(int mode) // 0 = SYS_PING, 1 = SYS_VERSION
{
    if (!uarts_probe_begin(PROBE_UART_IDX))
    {
        return NULL;
    }
    cJSON *o = cJSON_CreateObject();
    uint8_t pl[16];
    const int64_t t0 = now_ms();
    if (!o)
    {
        uarts_probe_end(PROBE_UART_IDX);
        return NULL;
    }
    mt_send(0x21, mode == 0 ? 0x01 : 0x02);
    int n = mt_recv(pl, sizeof(pl), 0x61, mode == 0 ? 0x01 : 0x02);
    int rtt = (int)(now_ms() - t0);
    uarts_probe_end(PROBE_UART_IDX);
    if (n < 0)
    {
        cJSON_AddBoolToObject(o, "ok", false);
        return o;
    }
    cJSON_AddBoolToObject(o, "ok", true);
    cJSON_AddNumberToObject(o, "rtt", rtt);
    if (mode == 0)
    {
        // capabilities bitfield (2 bytes)
        uint16_t cap = n >= 2 ? (uint16_t)(pl[0] | (pl[1] << 8)) : (uint16_t)pl[0];
        cJSON_AddNumberToObject(o, "cap", cap);
        cJSON_AddStringToObject(o, "type", "znp");
    }
    else
    {
        // transport, product, major, minor, maintenance
        char ver[24] = {0};
        if (n >= 4)
        {
            snprintf(ver, sizeof(ver), "%u.%u.%u", pl[2], pl[3], pl[4]);
        }
        cJSON_AddStringToObject(o, "version", ver);
        cJSON_AddStringToObject(o, "type", "znp");
    }
    return o;
}
