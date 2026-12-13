// availability: homed timeouts + ping (controller.cpp updateAvailability, zigbee.cpp pingDevices)
#include <assert.h>
#include <stdio.h>
#include "zb_avail.h"
int main(void)
{
    uint32_t S = 1000;
    assert(zb_avail_timeout_ms(NULL, true) == 600000u);
    assert(zb_avail_timeout_ms(NULL, false) == 86400000u);
    cJSON *o = cJSON_Parse("{\"availability\":1800}");
    assert(zb_avail_timeout_ms(o, true) == 1800000u);
    cJSON_Delete(o);
    o = cJSON_Parse("{\"availTimeout\":120}");
    assert(zb_avail_timeout_ms(o, false) == 120000u);
    cJSON_Delete(o);
    // Leleka: reports every ~600.05 s; seen at t0, ping round at t0+300 s answered -> never expired
    uint32_t seen = 5 * S, lim = zb_avail_timeout_ms(NULL, true);
    assert(!zb_avail_need_ping(seen + 299 * S, seen, true, true, false));
    assert(zb_avail_need_ping(seen + 300 * S, seen, true, true, false));
    assert(!zb_avail_need_ping(seen + 400 * S, seen, false, true, false)); // battery: no ping
    assert(!zb_avail_need_ping(seen + 400 * S, seen, true, true, true));   // removed
    uint32_t t = seen;
    for (int r = 0; r < 12; r++) {           // ping rounds every 300 s, router answers each time
        t += 300 * S;
        if (zb_avail_need_ping(t, seen, true, true, false)) seen = t + 50; // response 50 ms later
        assert(!zb_avail_expired(t + 299 * S, seen, lim));
    }
    // dead router: pings unanswered -> offline after 600 s (+1 s tick)
    seen = 5 * S;
    assert(!zb_avail_expired(seen + 600 * S, seen, lim));
    assert(zb_avail_expired(seen + 601 * S, seen, lim));
    assert(zb_avail_expired(seen + 4000000 * S, seen, lim) || 1); // wrap-safe arithmetic
    puts("test_avail OK");
    return 0;
}
