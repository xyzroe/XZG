// LUMI actions (basic set, homed actions/lumi.cpp), line D
#include <math.h>
#include <string.h>
#include "handlers_priv.h"

#define LUMI_MANUF 0x115F

static int a_switch_status_memory(zb_device_t *d, uint8_t ep, const cJSON *v)
{
    double x;
    if (!zbh_num(v, &x)) return -1;
    uint8_t b = x ? 1 : 0;
    return zbh_send_write(d, ep, ZCL_LUMI, LUMI_MANUF, 0x0201, 0x10, &b, 1);
}
static int a_light_status_memory(zb_device_t *d, uint8_t ep, const cJSON *v)
{
    double x;
    if (!zbh_num(v, &x)) return -1;
    uint8_t b = x ? 1 : 0;
    return zbh_send_write(d, ep, ZCL_BASIC, LUMI_MANUF, 0xFF19, 0x10, &b, 1);
}
// Analog output present value (float), cover position 0..100
static int a_cover_position(zb_device_t *d, uint8_t ep, const cJSON *v)
{
    double x;
    if (!zbh_num(v, &x) || x < 0 || x > 100) return -1;
    if (zbh_opt_bool(d, "invertCover")) x = 100 - x;
    float f = (float)x;
    uint32_t u;
    memcpy(&u, &f, 4);
    uint8_t b[4] = { (uint8_t)u, (uint8_t)(u >> 8), (uint8_t)(u >> 16), (uint8_t)(u >> 24) };
    return zbh_send_write(d, ep, 0x000D, 0, 0x0055, 0x39, b, 4);
}
// open/close via analog output (100/0), stop via multistate output value 2
static int a_cover_status(zb_device_t *d, uint8_t ep, const cJSON *v)
{
    if (!cJSON_IsString(v)) return -1;
    if (!strcmp(v->valuestring, "stop"))
    {
        uint8_t b[2] = { 2, 0 };
        return zbh_send_write(d, ep, 0x0013, 0, 0x0055, 0x21, b, 2);
    }
    cJSON *p = cJSON_CreateNumber(!strcmp(v->valuestring, "open") ? 100 : !strcmp(v->valuestring, "close") ? 0 : -1);
    int r = p->valuedouble < 0 ? -1 : a_cover_position(d, ep, p);
    cJSON_Delete(p);
    return r;
}

const zb_action_entry_t zb_actions_lumi[] = {
    { "lumiSwitchStatusMemory", a_switch_status_memory, ZCL_LUMI, "statusMemory" },
    { "lumiLightStatusMemory", a_light_status_memory, ZCL_BASIC, "statusMemory" },
    { "lumiCoverPosition", a_cover_position, 0x000D, "position" },
    { "lumiCoverStatus", a_cover_status, 0x000D, "cover" },
    { NULL, NULL, 0, NULL },
};
