// cc -I main -o /tmp/bootgate_test tools/test/bootgate_test.c && /tmp/bootgate_test
#include <assert.h>
#include <stdio.h>
#include "utils/bootgate_logic.h"

int main(void)
{
    assert(bootgate_decide(0, false, false, true, true) == BG_NOTHING);
    // no network: wait, then open at BOOTGATE_NONET_S
    assert(bootgate_decide(10, true, false, true, false) == BG_WAIT);
    assert(bootgate_decide(BOOTGATE_NONET_S, true, false, true, false) == BG_NO_NET);
    // network, work pending or running
    assert(bootgate_decide(20, true, true, true, false) == BG_WAIT);
    assert(bootgate_decide(20, true, true, false, true) == BG_WAIT);
    assert(bootgate_decide(20, true, true, false, false) == BG_TLS_DONE);
    // no SNTP: the check never runs -> soft deadline, but never in the middle of a download
    assert(bootgate_decide(BOOTGATE_SOFT_S, true, true, true, false) == BG_SOFT);
    assert(bootgate_decide(BOOTGATE_SOFT_S, true, true, true, true) == BG_WAIT);
    // hard deadline beats everything
    assert(bootgate_decide(BOOTGATE_HARD_S, true, true, true, true) == BG_HARD);
    assert(bootgate_decide(BOOTGATE_HARD_S, true, false, true, true) == BG_HARD);
    assert(BOOTGATE_NONET_S < BOOTGATE_SOFT_S && BOOTGATE_SOFT_S < BOOTGATE_HARD_S);
    for (int w = BG_WAIT; w <= BG_HARD; w++)
        assert(bootgate_why_str((bootgate_why_t)w)[0] != '?');
    // BLE pause: only when BLE runs and the heap is short; a PSRAM board (large 8-bit heap) never pauses
    assert(!bootgate_ble_pause_wanted(false, false, true, 1000, 1000));
    assert(bootgate_ble_pause_wanted(true, false, false, 25 * 1024, 20 * 1024));      // no-PSRAM ESP32 with the proxy on
    assert(bootgate_ble_pause_wanted(true, false, false, 60 * 1024, 16 * 1024));      // enough in total, block too small
    assert(!bootgate_ble_pause_wanted(true, false, false, 60 * 1024, 30 * 1024));     // no-PSRAM with room: no pause
    assert(bootgate_ble_pause_wanted(true, false, true, 48 * 1024, 43 * 1024));       // language download: always (no PSRAM)
    assert(!bootgate_ble_pause_wanted(true, true, true, 25 * 1024, 16 * 1024));       // PSRAM never pauses
    assert(!bootgate_ble_pause_wanted(true, true, false, 4000 * 1024, 4000 * 1024)); // PSRAM
    assert(BOOTGATE_TLS_FREE > 32 * 1024 && BOOTGATE_TLS_BLOCK > 18 * 1024);
    puts("bootgate_test: ok");
    return 0;
}
