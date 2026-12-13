#pragma once
// TI Z-Stack Monitor & Test (MT) frame codec. Pure C, no IDF deps (host-testable).
// Frame: 0xFE LEN CMD0 CMD1 DATA[LEN] FCS, FCS = XOR(LEN..DATA).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MT_SOF 0xFE
#define MT_MAX_DATA 250
#define MT_TYPE_POLL 0x00
#define MT_TYPE_SREQ 0x20
#define MT_TYPE_AREQ 0x40
#define MT_TYPE_SRSP 0x60
#define MT_SUB_SYS 0x01
#define MT_SUB_AF 0x04
#define MT_SUB_ZDO 0x05
#define MT_SUB_SAPI 0x06
#define MT_SUB_UTIL 0x07
#define MT_SUB_APP_CNF 0x0F

// 16-bit command ids (CMD0 << 8 | CMD1), SREQ form; SRSP = id | 0x4000
#define MT_SYS_RESET_REQ 0x4100
#define MT_SYS_RESET_IND 0x4180
#define MT_SYS_PING 0x2101
#define MT_SYS_VERSION 0x2102
#define MT_SYS_OSAL_NV_ITEM_INIT 0x2107
#define MT_SYS_OSAL_NV_READ 0x2108
#define MT_SYS_OSAL_NV_WRITE 0x2109
#define MT_SYS_OSAL_NV_DELETE 0x2112
#define MT_SYS_OSAL_NV_LENGTH 0x2113
#define MT_SYS_SET_TX_POWER 0x2114
#define MT_AF_REGISTER 0x2400
#define MT_AF_DATA_REQUEST 0x2401
#define MT_AF_DATA_REQUEST_EXT 0x2402
#define MT_AF_DATA_CONFIRM 0x4480
#define MT_AF_INCOMING_MSG 0x4481
#define MT_ZDO_MGMT_LEAVE_REQ 0x2534
#define MT_ZDO_MGMT_PERMIT_JOIN_REQ 0x2536
#define MT_ZDO_MSG_CB_REGISTER 0x253E
#define MT_ZDO_STARTUP_FROM_APP 0x2540
#define MT_ZDO_MGMT_PERMIT_JOIN_RSP 0x45B6
#define MT_ZDO_STATE_CHANGE_IND 0x45C0
#define MT_ZDO_END_DEVICE_ANNCE_IND 0x45C1
#define MT_ZDO_SRC_RTG_IND 0x45C4
#define MT_ZDO_LEAVE_IND 0x45C9
#define MT_ZDO_TC_DEV_IND 0x45CA
#define MT_ZDO_PERMIT_JOIN_IND 0x45CB
#define MT_ZDO_MSG_CB_INCOMING 0x45FF
#define MT_UTIL_GET_DEVICE_INFO 0x2700
#define MT_APP_CNF_BDB_START_COMMISSIONING 0x2F05
#define MT_APP_CNF_BDB_SET_CHANNEL 0x2F08
#define MT_APP_CNF_BDB_COMMISSIONING_NOTIFICATION 0x4F80

// NV ids
#define ZCD_NV_STARTUP_OPTION 0x0003
#define ZCD_NV_NIB 0x0021
#define ZCD_NV_NWK_ACTIVE_KEY_INFO 0x003A
#define ZCD_NV_NWK_ALTERN_KEY_INFO 0x003B
#define ZCD_NV_APS_USE_EXT_PANID 0x0047
#define ZCD_NV_EX_NWK_SEC_MATERIAL_TABLE 0x0007
#define MT_SYS_NV_WRITE 0x2134
#define MT_NIB_OFF_CHANLIST 40
#define ZCD_NV_EXTENDED_PAN_ID 0x002D
#define ZCD_NV_PRECFGKEY 0x0062
#define ZCD_NV_PRECFGKEYS_ENABLE 0x0063
#define ZCD_NV_PANID 0x0083
#define ZCD_NV_CHANLIST 0x0084
#define ZCD_NV_LOGICAL_TYPE 0x0087
#define ZCD_NV_ZDO_DIRECT_CB 0x008F
#define MT_NIB_MIN_LEN 116
#define MT_NIB_OFF_CHANNEL 24
#define MT_NIB_OFF_PANID 36
#define MT_NIB_OFF_EXTPAN 57

typedef struct { uint16_t cmd; uint8_t len; uint8_t data[MT_MAX_DATA]; } mt_frame_t;

static inline uint8_t mt_type(uint16_t cmd) { return (cmd >> 8) & 0xE0; }
static inline uint8_t mt_subsys(uint16_t cmd) { return (cmd >> 8) & 0x1F; }

// Encode into out (size >= len+5). Returns bytes written or 0 on error.
size_t mt_encode(uint16_t cmd, const uint8_t *data, uint8_t len, uint8_t *out, size_t out_sz);
uint8_t mt_fcs(const uint8_t *p, size_t n);

// Incremental parser. Feed bytes; callback per valid frame. Garbage before SOF is skipped,
// frames with bad FCS are dropped (counter). State persists across calls.
typedef void (*mt_frame_cb)(const mt_frame_t *f, void *arg);
typedef struct { uint8_t buf[MT_MAX_DATA + 5]; uint16_t n; uint32_t fcs_err, skipped; } mt_parser_t;
void mt_parser_reset(mt_parser_t *p);
void mt_parser_feed(mt_parser_t *p, const uint8_t *data, size_t len, mt_frame_cb cb, void *arg);

// Little-endian helpers
static inline uint16_t mt_le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t mt_le32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static inline uint64_t mt_le64(const uint8_t *p) { uint64_t v = 0; for (int i = 7; i >= 0; i--) v = (v << 8) | p[i]; return v; }
static inline uint8_t *mt_put16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; return p + 2; }
static inline uint8_t *mt_put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = v >> (8 * i); return p + 4; }
static inline uint8_t *mt_put64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = v >> (8 * i); return p + 8; }
