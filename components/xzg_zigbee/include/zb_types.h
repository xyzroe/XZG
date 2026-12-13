#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"
// Data model, see docs/ZIGBEE_INTERFACES.md §2
typedef enum { ZB_IV_NEW, ZB_IV_NODE_DESC, ZB_IV_ACTIVE_EP, ZB_IV_SIMPLE_DESC, ZB_IV_BASIC, ZB_IV_LIBRARY, ZB_IV_BIND_REPORT, ZB_IV_DONE, ZB_IV_FAILED } zb_interview_state_t;
typedef enum { ZB_LIB_NONE, ZB_LIB_PENDING, ZB_LIB_OK, ZB_LIB_MISSING, ZB_LIB_GENERIC } zb_lib_state_t;
// grp: Zigbee groups of the endpoint (homed Endpoint::groups()), see zb_groups.h
typedef struct { uint8_t ep; uint16_t profile, device_id; uint8_t n_in, n_out; uint16_t *in, *out; uint8_t n_grp; uint16_t *grp; } zb_endpoint_t;
struct zb_desc;
typedef struct zb_device {
  uint64_t ieee; uint16_t nwk; uint16_t manuf_code; uint8_t logical_type; uint8_t power_source;
  uint8_t interview; uint8_t lqi; bool rx_on_idle, active, removed; bool bound; /* bind/report sent this boot */ bool offline; bool st_dirty; uint32_t seen_ms; uint32_t st_saved_ms;
  uint32_t last_seen, joined;
  char name[48]; char manuf[33]; char model[33]; char fw[17];
  uint32_t lib_hash; uint8_t lib_state;
  uint8_t n_ep; zb_endpoint_t *ep;
  struct zb_desc *desc;
  cJSON *options;
  cJSON *state;
} zb_device_t;

// ---- Zigbee groups (zb_groups.h, docs §9): a group is published like a device under T/zigbee/group_<id>/... ----
#define ZB_GROUP_ID_MIN 1
#define ZB_GROUP_ID_MAX 0xFFF7
#define ZB_GROUP_IEEE_BASE 0x0200000000000000ULL // synthetic address: the first byte has the "locally administered"
#define ZB_GROUP_ID_STR_MAX 17                   // bit set, which no real device address has
static inline bool zb_is_group(uint64_t ieee) { return (ieee >> 48) == (ZB_GROUP_IEEE_BASE >> 48); }
static inline uint16_t zb_group_of(uint64_t ieee) { return zb_is_group(ieee) ? (uint16_t)ieee : 0; }
static inline uint64_t zb_group_ieee(uint16_t id) { return ZB_GROUP_IEEE_BASE | id; }
