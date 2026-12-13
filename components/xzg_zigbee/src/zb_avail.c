#include "zb_avail.h"

uint32_t zb_avail_timeout_ms(const cJSON *options, bool rx_on_idle)
{
    const cJSON *o = options ? cJSON_GetObjectItem(options, "availability") : NULL;
    if (!cJSON_IsNumber(o) && options)
        o = cJSON_GetObjectItem(options, "availTimeout");
    int to = cJSON_IsNumber(o) ? o->valueint : 0;
    return (to > 0 ? (uint32_t)to : rx_on_idle ? ZB_AVAIL_MAINS_S : ZB_AVAIL_BATT_S) * 1000u;
}

bool zb_avail_expired(uint32_t now, uint32_t seen, uint32_t timeout_ms)
{
    return now - seen > timeout_ms;
}

bool zb_avail_need_ping(uint32_t now, uint32_t seen, bool rx_on_idle, bool active, bool removed)
{
    return !removed && active && rx_on_idle && now - seen >= ZB_AVAIL_PING_MS;
}
