#pragma once
// ZCL frame + attribute codec (line A). Pure C, host-testable. Helpers for higher layers (handlers live in zcl/ - line D).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ZCL_FC_CLUSTER 0x01      // frame type: cluster specific
#define ZCL_FC_MANUF 0x04
#define ZCL_FC_DIR_SRV2CLI 0x08
#define ZCL_FC_DISABLE_DEFRSP 0x10

#define ZCL_CMD_READ_ATTR 0x00
#define ZCL_CMD_READ_ATTR_RSP 0x01
#define ZCL_CMD_WRITE_ATTR 0x02
#define ZCL_CMD_WRITE_ATTR_RSP 0x04
#define ZCL_CMD_CONFIG_REPORT 0x06
#define ZCL_CMD_CONFIG_REPORT_RSP 0x07
#define ZCL_CMD_REPORT_ATTR 0x0A
#define ZCL_CMD_DEFAULT_RSP 0x0B

#define ZCL_CLUSTER_GROUPS 0x0004
#define ZCL_GROUP_ADD 0x00
#define ZCL_GROUP_VIEW 0x01
#define ZCL_GROUP_GET_MEMBERSHIP 0x02
#define ZCL_GROUP_REMOVE 0x03
#define ZCL_GROUP_REMOVE_ALL 0x04
#define ZCL_CLUSTER_BASIC 0x0000
#define ZCL_BASIC_ZCL_VER 0x0000
#define ZCL_BASIC_APP_VER 0x0001
#define ZCL_BASIC_MANUF 0x0004
#define ZCL_BASIC_MODEL 0x0005
#define ZCL_BASIC_DATE 0x0006
#define ZCL_BASIC_POWER 0x0007
#define ZCL_BASIC_SW_BUILD 0x4000

typedef struct { uint8_t fc; uint16_t manuf; uint8_t tsn; uint8_t cmd; uint8_t hdr_len; } zcl_hdr_t;
typedef struct { uint16_t id; uint8_t status; uint8_t type; const uint8_t *val; uint16_t len; } zcl_attr_t;

// Parse ZCL header. Returns false if too short.
bool zcl_parse_hdr(const uint8_t *p, size_t n, zcl_hdr_t *h);
// Write header into out; returns header length (3 or 5).
size_t zcl_put_hdr(uint8_t *out, uint8_t fc, uint16_t manuf, uint8_t tsn, uint8_t cmd);
// Size of an attribute value of `type` at p (n bytes available). Returns -1 if unknown/short.
int zclf_value_size(uint8_t type, const uint8_t *p, size_t n);
// Iterate records of a payload (after header). kind: ZCL_CMD_READ_ATTR_RSP (id,status,[type,val]) or ZCL_CMD_REPORT_ATTR (id,type,val).
// Returns number of records passed to cb, -1 on malformed payload (records before the error were delivered).
typedef void (*zcl_attr_cb)(const zcl_attr_t *a, void *arg);
int zcl_parse_attrs(uint8_t kind, const uint8_t *p, size_t n, zcl_attr_cb cb, void *arg);
// Build complete frames (header + payload). Return length or 0.
size_t zclf_build_read(uint8_t *out, size_t sz, uint8_t tsn, uint16_t manuf, const uint16_t *ids, uint8_t n_ids);
size_t zclf_build_write(uint8_t *out, size_t sz, uint8_t tsn, uint16_t manuf, uint16_t id, uint8_t type, const uint8_t *val, uint16_t len);
size_t zcl_build_config_report(uint8_t *out, size_t sz, uint8_t tsn, uint16_t manuf, uint16_t id, uint8_t type, uint16_t min_s, uint16_t max_s, uint64_t change);
size_t zcl_build_default_rsp(uint8_t *out, size_t sz, uint8_t fc_in, uint16_t manuf, uint8_t tsn, uint8_t cmd, uint8_t status);
// Groups cluster (0x0004), cluster specific. Request: ADD/VIEW/REMOVE carry the groupId (ADD sends an empty
// group name like homed ZigBee::groupRequest), GET_MEMBERSHIP asks for the one groupId, REMOVE_ALL none.
size_t zcl_build_group(uint8_t *out, size_t sz, uint8_t tsn, uint8_t cmd, uint16_t group);
#define ZCL_GROUP_STATUS_NO_SPACE 0x89
#define ZCL_GROUP_STATUS_DUPLICATE 0x8A
#define ZCL_GROUP_STATUS_NOT_FOUND 0x8B
typedef struct {
    uint8_t cmd;        // response command
    uint8_t status;     // ADD/VIEW/REMOVE: 0 ok, 0x89 no space, 0x8A duplicate, 0x8B not found (homed zcl.h); 0 otherwise
    uint16_t group;     // ADD/VIEW/REMOVE
    const uint8_t *name; uint8_t name_len; // VIEW
    const uint8_t *list; uint8_t n_list;   // GET_MEMBERSHIP: n_list uint16 LE group ids
    uint8_t capacity;                        // GET_MEMBERSHIP
} zcl_group_rsp_t;
// Parse a Groups cluster response (after the ZCL header). false = not one / too short.
bool zcl_parse_group_rsp(const uint8_t *p, size_t n, zcl_hdr_t *h, zcl_group_rsp_t *r);

// Value conversion
bool zcl_is_analog(uint8_t type);
bool zcl_attr_int(const zcl_attr_t *a, int64_t *out);   // bool/bitmap/uint/int/enum/data
bool zcl_attr_float(const zcl_attr_t *a, double *out); // + semi/single/double
size_t zcl_attr_str(const zcl_attr_t *a, char *out, size_t sz); // char/octet string (non-printable -> '.'), trims trailing NUL/space
