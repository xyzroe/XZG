// autos_port.h - platform vtable the glue (main/auto_glue.c, A3) gives the engine (FROZEN CONTRACT, step 0).
// Every function is called from the auto task only. All "do" callbacks only QUEUE work and return at once;
// none may block on another component. NULL members are allowed: the engine then treats the block as failed
// ("err:unsupported" result) or the condition as false. Return codes: 0 = ok/queued, < 0 = refused/failed.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct autos_port {
    uint32_t (*now_ms)(void);                       // monotonic ms (wraps; engine uses unsigned differences)
    bool (*wall)(struct tm *lt, uint32_t *epoch);   // local time + unix time; false = clock not set (time blocks idle)

    // zb: current value of `key` as a JSON literal (truncated to n-1), age_s = seconds since last report
    //     key "" = availability (zb_online fallback when no avail event was seen since start): true for a known
    //     device, out = "true"/"false", age_s = 0 when online, UINT32_MAX when offline. Never called from a hook.
    bool (*zb_get)(uint64_t ieee, const char *key, char *out, size_t n, uint32_t *age_s);
    int (*zb_set)(uint64_t ieee, uint8_t ep, const char *json);   // ieee may be a group pseudo-IEEE (glue resolves)
    uint64_t (*zb_group)(uint16_t group);                          // group id -> pseudo-IEEE for zb_set; 0 = none

    // ble: scaled value (raw / 10^dec) of mac/prop/inst, age_s since last advert
    bool (*ble_get)(uint64_t mac, uint8_t prop, uint8_t inst, float *val, uint32_t *age_s);
    int (*ble_cmd)(const char *name, const char *json, int len);
    int (*ir_cmd)(const char *name, const char *json, int len);   // name = "send" or a preset name

    int (*mqtt_pub)(const char *topic, const char *payload, int qos, bool retain); // topic already absolute; glue refuses
                                                                                   // <topic>/cmd/# and when disconnected
    bool (*mqtt_up)(void);
    const char *(*mqtt_base)(void);                 // mqttCfg.topic, used to expand "~/x"; NULL/"" = "~/" refused

    int (*radio_reset)(int uart);                   // glue enforces busy check + 1 per 10 min per uart
    int (*restart)(void);                           // glue enforces 1/h, not within 10 min of boot, delay 3 s

    void (*log)(uint8_t rule, const char *line);    // log ring + SSE auto_log + ESP_LOGI; line has no timestamp
    void (*state)(uint8_t rule, const char *res);   // SSE auto_state after each run
    void (*save_enabled)(uint8_t rule, bool on);    // persist "on" of one rule (rules.json rewrite; rate-limit disable
                                                    // and safe-mode disable use it too)
    void (*running)(uint8_t rule);                  // safe-mode RTC marker: rule id while its actions dispatch, 0 = idle

    float lat, lon;                                 // for sunrise/sunset; both 0 = unknown (sun times never match)
} autos_port_t;

#ifdef __cplusplus
}
#endif
