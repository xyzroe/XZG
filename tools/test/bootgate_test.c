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
    puts("bootgate_test: ok");
    return 0;
}
