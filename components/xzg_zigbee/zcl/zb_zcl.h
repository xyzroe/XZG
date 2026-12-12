#pragma once
// ZCL helpers (line D): frame header, typed values, attribute iteration, command builders.
// Pure C, no IDF dependencies (host-testable, tests/zigbee/).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Clusters
#define ZCL_BASIC 0x0000
#define ZCL_POWER_CFG 0x0001
#define ZCL_DEVICE_TEMP 0x0002
#define ZCL_ON_OFF 0x0006
#define ZCL_LEVEL 0x0008
#define ZCL_ANALOG_INPUT 0x000C
#define ZCL_MULTISTATE_INPUT 0x0012
#define ZCL_WINDOW_COVERING 0x0102
#define ZCL_THERMOSTAT 0x0201
#define ZCL_COLOR 0x0300
#define ZCL_ILLUMINANCE 0x0400
#define ZCL_TEMPERATURE 0x0402
#define ZCL_PRESSURE 0x0403
#define ZCL_HUMIDITY 0x0405
#define ZCL_OCCUPANCY 0x0406
#define ZCL_CO2 0x040D
#define ZCL_PM25 0x042A
#define ZCL_IAS_ZONE 0x0500
#define ZCL_METERING 0x0702
#define ZCL_ELECTRICAL 0x0B04
#define ZCL_TUYA 0xEF00
#define ZCL_LUMI 0xFCC0

// Foundation commands
#define ZCL_CMD_READ 0x00
#define ZCL_CMD_READ_RSP 0x01
#define ZCL_CMD_WRITE 0x02
#define ZCL_CMD_WRITE_RSP 0x04
#define ZCL_CMD_REPORT 0x0A
#define ZCL_CMD_DEFAULT_RSP 0x0B

// Frame control
#define ZCL_FC_CLUSTER 0x01   // frame type = cluster specific
#define ZCL_FC_MANUF 0x04     // manufacturer specific (code present)
#define ZCL_FC_DIR_SRV 0x08   // direction server -> client
#define ZCL_FC_NO_DEF_RSP 0x10

typedef struct {
    uint8_t fc; uint16_t manuf; uint8_t tsn, cmd;
    const uint8_t *payload; uint16_t plen;
} zcl_frame_t;

// Parses the header; false on truncated frame.
bool zcl_parse(const uint8_t *buf, uint16_t len, zcl_frame_t *out);
static inline bool zcl_is_cluster_cmd(const zcl_frame_t *f) { return (f->fc & 0x03) == ZCL_FC_CLUSTER; }

// Size of a value of `type` at p (needs avail bytes for strings); 0 = unknown/truncated.
uint16_t zcl_value_size(uint8_t type, const uint8_t *p, uint16_t avail);
// Numeric decode (bool/uint/int/enum/bitmap up to 64 bit, float single). false for non numeric.
bool zcl_value_num(uint8_t type, const uint8_t *p, uint16_t avail, double *out);
// Strings (0x41 octet, 0x42 char): copy to buf (NUL-terminated). false otherwise.
bool zcl_value_str(uint8_t type, const uint8_t *p, uint16_t avail, char *buf, size_t bufsz);

typedef struct { uint16_t id; uint8_t type; const uint8_t *val; uint16_t vlen; } zcl_attr_t;
// Iterates attribute records of a Report (0x0A) or Read Response (0x01) payload.
// Read-rsp records with status != 0 are skipped. Returns number of records passed to cb.
typedef void (*zcl_attr_cb)(const zcl_attr_t *a, void *arg);
int zcl_foreach_attr(const zcl_frame_t *f, zcl_attr_cb cb, void *arg);

// Builders, return frame length (0 = does not fit). tsn chosen by caller.
uint16_t zcl_build_cmd(uint8_t *buf, uint16_t cap, bool cluster_specific, uint16_t manuf, uint8_t tsn, uint8_t cmd,
                       const uint8_t *payload, uint16_t plen);
uint16_t zcl_build_write(uint8_t *buf, uint16_t cap, uint16_t manuf, uint8_t tsn, uint16_t attr, uint8_t type,
                         const uint8_t *val, uint16_t vlen);
uint16_t zcl_build_read(uint8_t *buf, uint16_t cap, uint16_t manuf, uint8_t tsn, const uint16_t *attrs, int n);

static inline uint16_t zcl_le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t zcl_be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
