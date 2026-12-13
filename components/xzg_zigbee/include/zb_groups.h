#pragma once
// Zigbee groups: ZCL Groups cluster (0x0004) membership on the device endpoints, group commands over APS
// multicast, each group published like a device. Mechanism of homed-service-zigbee (ZigBee::groupRequest,
// restoreGroups, groupAction, Endpoint::groups()). See docs/ZIGBEE_INTERFACES.md §9.
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"
#include "esp_err.h"
#include "zb_adapter.h"
#include "zb_types.h"

#define ZB_GROUP_ID_MIN 1
#define ZB_GROUP_ID_MAX 0xFFF7
#define ZB_GROUP_MAX 64
// A group is published like a device under T/zigbee/<id>/... with the id "group_<groupId>". Internally it carries a
// synthetic IEEE whose first byte has the "locally administered" bit set: no real device address has it.
// Group addresses (zb_group_ieee() etc.): zb_types.h. The id string of a group is "group_<id>" (zb_group_id_str).

// Endpoint group list (homed Endpoint::groups()); persisted in devdb as "g" of the endpoint.
bool zb_ep_group_has(const zb_endpoint_t *e, uint16_t id);
void zb_ep_group_set(zb_endpoint_t *e, const uint16_t *ids, uint8_t n); // replaces the list (NULL/0 = clear)
int zb_ep_group_add(zb_endpoint_t *e, uint16_t id);                     // 0 added, 1 already there, <0 no memory
int zb_ep_group_remove(zb_endpoint_t *e, uint16_t id);                  // 1 removed, 0 was not there

typedef enum { ZB_GROUP_OP_ADD = 0, ZB_GROUP_OP_REMOVE, ZB_GROUP_OP_REMOVE_ALL, ZB_GROUP_OP_VIEW, ZB_GROUP_OP_MEMBERSHIP } zb_group_op_t;

// ---- any task (they lock the core) ----
// "group_<id>" for a group IEEE, else the 16 hex digits of the device address.
const char *zb_group_id_str(uint64_t ieee, char out[ZB_GROUP_ID_STR_MAX]);
// {"groups":[GROUP...]} with GROUP = {"id","name","members":[{"ieee","nwk","ep","name","online"}],"exposes":[EXP...],"state":{..},"online"}
cJSON *zb_groups_json(void);
cJSON *zb_group_json(uint16_t id); // GROUP, NULL = unknown
// GROUP + "exposes" (zb_expose_json) of one group device
cJSON *zb_group_dev_json(const zb_device_t *g);
const zb_device_t *zb_group_dev(uint64_t ieee); // the group device of a group IEEE, NULL otherwise
int zb_group_count(void);
const zb_device_t *zb_group_at(int i);
// REST/MQTT entry: {"action":"create"|"delete"|"member"|"set","id":N,"name"?,"ieee"?,"ep"?,"cmd"?,"force"?,"values"?}
// member: cmd = "add"|"remove"|"removeAll"|"view"|"membership" (ZCL request to the endpoint, waits for the response),
// force drops the membership without asking the device. *out (optional) = {"ok":true,"status":0,"pending":false,...}.
esp_err_t zb_group_api(const cJSON *cmd, cJSON **out);

// (core lock held) members of a group; a device with two endpoints in the group gives two entries
typedef struct { zb_device_t *d; uint8_t ep; } zb_group_member_t;
int zb_group_members(uint16_t id, zb_group_member_t *out, int max);
void zb_group_forget(zb_device_t *d);                    // device removed: drop its pending request / restore

// ---- zb core task (core lock held), called from the glue ----
void zb_groups_init(void);            // after zb_devdb_load(): load <fs>/groups.json, build the group devices
void zb_group_tick(uint32_t now);     // timeouts/retries of the running request, restore timer, group availability
void zb_group_on_zcl(zb_device_t *d, const zb_evt_t *e); // ZCL frame of a device: Groups cluster / default response
void zb_group_on_state(const zb_device_t *d);            // a member reported state: refresh the states of its groups
void zb_group_devices_changed(void);                     // interview / library / removal: rebuild the group devices
esp_err_t zb_group_restore(uint64_t ieee);               // homed restoreGroups: re-add the groups of a device (mains, 10 s later)
bool zb_group_last(uint64_t *ieee, uint16_t *group, uint8_t *status); // result of the last finished request
void zb_group_cmd_core(const cJSON *j);                   // ZB_CMD_GLUE {"op":"group",...} = the commands of zb_group_api()
