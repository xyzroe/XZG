// cc -I main -o /tmp/ldr_write_test tools/test/ldr_write_test.c && /tmp/ldr_write_test
// Simulates the loader writer of main/ota.c (issue #373): the header sector is written last, so a download cut at any
// point leaves a blank header; only a complete image gets one.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "utils/ldr_write_logic.h"
#include "utils/bootgate_logic.h"

#define SZ (20000u)
static unsigned char flash[SZ], img[SZ], hdr[LDRW_HOLD];

// writes chunks of len bytes until cut (bytes) arrived; returns written
static size_t run(size_t chunk, size_t cut)
{
    memset(flash, 0xFF, sizeof flash);
    size_t w = 0;
    int hdr_done = 0;
    while (w < cut)
    {
        size_t len = cut - w < chunk ? cut - w : chunk;
        size_t held = ldrw_held(w, len, LDRW_HOLD);
        memcpy(hdr + w, img + w, held);
        memcpy(flash + w + held, img + w + held, len - held);
        w += len;
        if (ldrw_complete(w, SZ))
        {
            assert(!hdr_done);
            memcpy(flash, hdr, LDRW_HOLD);
            hdr_done = 1;
        }
    }
    return w;
}

static int blank_header(void)
{
    for (size_t i = 0; i < LDRW_HOLD; i++)
        if (flash[i] != 0xFF)
            return 0;
    return 1;
}

int main(void)
{
    for (size_t i = 0; i < SZ; i++)
        img[i] = (unsigned char)(i * 7 + 1) == 0xFF ? 0 : (unsigned char)(i * 7 + 1);
    assert(ldrw_held(0, 1024, LDRW_HOLD) == 1024);
    assert(ldrw_held(3584, 1024, LDRW_HOLD) == 512);
    assert(ldrw_held(4096, 1024, LDRW_HOLD) == 0);
    assert(ldrw_held(0, 10000, LDRW_HOLD) == LDRW_HOLD);
    assert(!ldrw_complete(0, 0) && !ldrw_complete(SZ - 1, SZ) && ldrw_complete(SZ, SZ));
    const size_t chunks[] = {1, 100, 1024, 3000, 4096, 5000, SZ};
    for (size_t c = 0; c < sizeof chunks / sizeof chunks[0]; c++)
    {
        for (size_t cut = 0; cut < SZ; cut += 97)
        {
            run(chunks[c], cut);
            assert(blank_header()); // any interruption: no header
            assert(cut <= LDRW_HOLD || !memcmp(flash + LDRW_HOLD, img + LDRW_HOLD, cut - LDRW_HOLD));
        }
        run(chunks[c], SZ);
        assert(!memcmp(flash, img, SZ)); // complete: identical image
    }
    // the parts job (loader write) and the language download always pause BLE on a no-PSRAM board
    assert(bootgate_ble_pause_always("parts") && bootgate_ble_pause_always("lang"));
    assert(!bootgate_ble_pause_always("check") && !bootgate_ble_pause_always("fs") && !bootgate_ble_pause_always(NULL));
    assert(bootgate_ble_pause_wanted(true, false, bootgate_ble_pause_always("parts"), 100 * 1024, 60 * 1024));
    assert(!bootgate_ble_pause_wanted(true, true, bootgate_ble_pause_always("parts"), 30 * 1024, 20 * 1024));
    puts("ldr_write_test: ok");
    return 0;
}
