#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "cJSON.h"
#include "zb_types.h"
// Discovery hooks, see docs/ZIGBEE_INTERFACES.md §5. Exposes + HA discovery live in mqtt/disc_ha.c (line E).
//
// One expose of a device, as published by zb_expose_list(): description mode ("e" + "o" of §3.1, device
// options win) or derived from the in-clusters in generic mode (§3.3). Strings point into the description
// or into static memory and stay valid while the device is not re-interviewed.
typedef struct {
    const char *name;   // expose name ("switch", "power", ...)
    char key[40];       // state key of zb_mqtt: name or name_<ep>
    uint8_t ep;
    const char *type;   // sensor, binary, switch, toggle, select, number, button, light, cover, thermostat, lock
    const char *unit, *cls, *access, *state; // "o" of the description; access r/rw/w, state = state class
    double min, max, step;                   // 0 = absent
    const cJSON *opt;   // whole (merged) option object, NULL = none
    bool multi;         // keys carry "_<ep>"
} zb_expose_t;
typedef void (*zb_expose_cb_t)(const zb_device_t *d, const zb_expose_t *x, void *arg);
void zb_expose_list(const zb_device_t *d, zb_expose_cb_t cb, void *arg);
// Web/REST view of zb_expose_list(): array of {name, ep, key, type, unit, class, access}; the same exposes
// as HA/HOMEd discovery (generic mode: the shared generic table). Caller owns the result.
cJSON *zb_expose_json(const zb_device_t *d);

// Core -> discovery: after interview / library change / rename (core task) and when a device is removed.
void zb_disc_publish(const zb_device_t *d);
void zb_disc_remove(uint64_t ieee);

// ---- HA MQTT discovery (line E) ----
// Retained configs on <prefix>/<component>/<ieee>/<key>/config; every config reads our existing topics
// (base/zigbee/<ieee>/state|avail|set) through value templates, nothing else is published.
typedef struct {
    int (*pub)(const char *topic, const char *data, int len, int qos, int retain); // <0 = failed / not connected
    const char *(*base)(void);      // mqttCfg.topic
    const char *(*ha_prefix)(void); // effective discovery prefix (read at publish time: live setting)
    const char *(*device_id)(void); // systemCfg.deviceId = via_device of the zigbee devices
    bool (*enabled)(void);          // mqttCfg.discovery (MQTT page, live)
} zb_disc_io_t;
void zb_disc_set_io(const zb_disc_io_t *io);
// Implemented by the integration glue (zb_glue.c): zb_disc_publish() for every device, core task
void zb_disc_resend_hook(void);
void zb_disc_on_connect(void); // MQTT task, after (re)connect: all configs again (the broker may be new)
void zb_disc_tick(void);       // core task, every 100 ms: drains the queue, ZB_DISC_RATE configs per second
#define ZB_DISC_RATE 5
typedef struct { uint32_t queued, published, cleared, deduped; } zb_disc_stats_t;
void zb_disc_stats(zb_disc_stats_t *out);

// Config builder (IDF-free, host-tested): the expose x of device d gives zb_ha_count() configs;
// zb_ha_build() returns config #idx as malloc'd JSON (caller frees) with component + object id, NULL past the end.
typedef struct { const char *base, *prefix, *device_id; } zb_ha_ctx_t;
int zb_ha_count(const zb_device_t *d, const zb_expose_t *x);
char *zb_ha_build(const zb_ha_ctx_t *c, const zb_device_t *d, const zb_expose_t *x, int idx, char comp[16], char obj[48]);
