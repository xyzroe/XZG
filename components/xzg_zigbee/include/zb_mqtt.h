#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"
#include "zb_types.h"
// MQTT T/zigbee/..., see docs/ZIGBEE_INTERFACES.md §5
void zb_mqtt_on_connect(void);                                   // subscribe + publish status
bool zb_mqtt_on_data(const char *topic, int tlen, const char *data, int dlen); // true = consumed
void zb_mqtt_publish_state(uint64_t ieee);

// ---- line D extensions (additive) ----
// Transport, provided by main/mqtt.c (keeps the esp_mqtt client private there).
typedef struct {
    int (*pub)(const char *topic, const char *data, int len, int qos, int retain); // <0 = failed / not connected
    int (*sub)(const char *topic, int qos);
    const char *(*base)(void);  // mqttCfg.topic
    uint32_t (*now_ms)(void);
} zb_mqtt_io_t;
void zb_mqtt_set_io(const zb_mqtt_io_t *io);

// Core side (line A). find() is used from the core task only (publish_state/tick); set/cmd are called
// from the MQTT task and must copy + post to the core queue (D6). json strings are NUL-terminated.
typedef struct {
    zb_device_t *(*find)(uint64_t ieee);
    int (*set)(uint64_t ieee, uint8_t ep, const char *values_json);   // {"status":"on"}
    int (*cmd)(const char *name, const char *json);                   // permitJoin/remove/rename/reinterview/bind
    cJSON *(*status)(void);                                           // §5 status object, caller frees
} zb_mqtt_core_t;
void zb_mqtt_set_core(const zb_mqtt_core_t *c);

// Publish helpers (core task). State: d->state + linkQuality; identical payloads are skipped, a device
// publishes at most every ZB_MQTT_MIN_MS and all devices together ZB_MQTT_RATE per second; postponed
// states are flushed by zb_mqtt_tick() (call every 100 ms). force = bypass dedup (not the rate limit).
#define ZB_MQTT_MIN_MS 200
#define ZB_MQTT_RATE 20
void zb_mqtt_publish_device(zb_device_t *d, bool force); // event keys (action*/event*/scene*) are removed from d->state once published
void zb_mqtt_publish_avail(uint64_t ieee, bool online);
void zb_mqtt_publish_event(const char *event, uint64_t ieee, const char *extra); // T/zigbee/event {"event","ieee",...extra}; extra = more JSON fields or NULL
void zb_mqtt_publish_status(void);
void zb_mqtt_remove(uint64_t ieee);                               // clear retained state/avail (+ discovery hook)
void zb_mqtt_tick(void);
void zb_mqtt_ieee_str(uint64_t ieee, char out[17]);
bool zb_mqtt_parse_ieee(const char *s, int len, uint64_t *out);
// Groups are published like devices under T/zigbee/group_<id>/... (docs §9): id string of a device or group
const char *zb_group_id_str(uint64_t ieee, char out[ZB_GROUP_ID_STR_MAX]);
typedef struct { uint32_t published, deduped, postponed, rx_set, rx_cmd, rx_bad; } zb_mqtt_stats_t;
void zb_mqtt_stats(zb_mqtt_stats_t *out);
