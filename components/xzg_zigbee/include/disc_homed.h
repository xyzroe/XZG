#pragma once
// HOMEd discovery for the local Zigbee coordinator (stage 6, mqtt/disc_homed.c), docs/ZIGBEE_INTERFACES.md §5.
//
// Config-only: one retained device definition per Zigbee device on <<homedPrefix>>/custom/zb_<ieee>
// (HOMEd Custom >= 2.2.0, "device definitions from retained service topic"). The definition only DESCRIBES
// our own topics (T/zigbee/<ieee>/state|set|avail): homed-custom subscribes to them, publishes
// homed/{expose,fd,device}/custom/<id> itself and routes homed/td/custom/<id> back to T/zigbee/<ieee>/set/<key>.
// Nothing is published twice and no state is duplicated in HOMEd format.
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"
#include "zb_mqtt.h"
#include "zb_types.h"

#define ZB_HOMED_PREFIX_MAX 23 // = sizeof(mqttCfg.homedPrefix) - 1
#define ZB_HOMED_RATE_MS 200   // one definition per 200 ms = 5 / s (contract §5)
#define ZB_HOMED_TOPIC_MAX 96  // "<prefix>/custom/zb_<16 hex>"

void zb_disc_homed_configure(bool enable, const char *prefix); // enable/prefix; may be called again (live)
void zb_disc_homed_set_cfg(bool (*en)(void), const char *(*prefix)(void)); // live enable/prefix getters
void zb_disc_homed_set_io(const zb_mqtt_io_t *io);             // transport (same io as zb_mqtt)
void zb_disc_homed_connected(void); // from zb_mqtt_on_connect (MQTT task): re-send every definition
void zb_disc_homed_tick(void);      // from zb_mqtt_tick (zb core task): device scan + rate-limited publishing
void zb_disc_homed_remove(uint64_t ieee); // zb core task: clear the retained definition

// ---- IDF-free part (host tests) ----
// The definition object of a device, caller frees. NULL on bad arguments (a device without a description
// gets the generic exposes of its in-clusters, §3.3).
cJSON *zb_homed_definition(const zb_device_t *d, const char *base);
void zb_homed_id(uint64_t ieee, char id[24]);  // "zb_<ieee>" = HOMEd device identifier
const char *zb_homed_special(const char *name, const char **ro); // special expose -> its state key lists (rw, ro), NULL = none
void zb_homed_topic(uint64_t ieee, char *topic, size_t n); // "<prefix>/custom/<id>" with the configured prefix
