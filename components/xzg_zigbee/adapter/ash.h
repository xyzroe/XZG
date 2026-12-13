#pragma once
// ASH (Asynchronous Serial Host) layer of Silicon Labs EZSP NCPs for adapter/ezsp.c: frame codec + streaming
// splitter. The primitives (CRC-16 CCITT, data randomization, byte stuffing = ash_build, ezsp_split) are the
// existing ones of main/utils/radio_parse.h; this file only adds what they lack. It does not include mt.h
// (both declare mt_fcs). Host tests: tests/zigbee/test_ezsp.c.
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <stdint.h>

#define ASH_MAX_DATA 200
typedef struct {
    uint8_t ctrl;                       // ASH control byte
    uint8_t len;                        // body length
    uint8_t data[ASH_MAX_DATA];         // body; data frames arrive randomized (see ezsp_decode)
    uint8_t seq, fc, off;               // EZSP frame: sequence, frame control low, body offset of the frame id
    uint16_t id;                        // frame id
} ash_frame_t;
// Data frame -> EZSP frame: derandomizes the body and splits it (ezsp_split). false = not an EZSP frame.
bool ezsp_decode(ash_frame_t *f);
// homed parsePacket: a reply has the response bit and neither callback-type bit (0x18)
static inline bool ezsp_is_response(const ash_frame_t *f) { return (f->fc & 0x80) && !(f->fc & 0x18); }
// status byte of a response and the data after it (status is 1 byte before v14, 4 bytes from v14 on)
static inline uint8_t ezsp_status(const ash_frame_t *f) { return f->len > f->off ? f->data[f->off] : 0; }
static inline const uint8_t *ezsp_body(const ash_frame_t *f, uint8_t ver) { return f->data + f->off + (ver < 14 ? 1 : 4); }
static inline uint8_t ezsp_body_len(const ash_frame_t *f, uint8_t ver)
{
    uint8_t n = (uint8_t)(f->off + (ver < 14 ? 1 : 4));
    return f->len > n ? (uint8_t)(f->len - n) : 0;
}

// EZSP frame ids used by the driver (names as in the EZSP Reference Manual)
#define EZSP_ID_VERSION 0x0000
#define EZSP_ID_REGISTER_ENDPOINT 0x0002
#define EZSP_ID_SET_CONCENTRATOR 0x0010
#define EZSP_ID_SET_MANUFACTURER_CODE 0x0015
#define EZSP_ID_NETWORK_INIT 0x0017
#define EZSP_ID_NETWORK_STATUS 0x0018
#define EZSP_ID_STACK_STATUS_HANDLER 0x0019
#define EZSP_ID_FORM_NETWORK 0x001E
#define EZSP_ID_LEAVE_NETWORK 0x0020
#define EZSP_ID_PERMIT_JOINING 0x0022
#define EZSP_ID_TRUST_CENTER_JOIN_HANDLER 0x0024
#define EZSP_ID_GET_IEEE_ADDRESS 0x0026
#define EZSP_ID_GET_NETWORK_PARAMETERS 0x0028
#define EZSP_ID_SEND_UNICAST 0x0034
#define EZSP_ID_SEND_MULTICAST 0x0038
#define EZSP_ID_MESSAGE_SENT_HANDLER 0x003F
#define EZSP_ID_INCOMING_MESSAGE_HANDLER 0x0045
#define EZSP_ID_GET_CONFIGURATION_VALUE 0x0052
#define EZSP_ID_SET_CONFIGURATION_VALUE 0x0053
#define EZSP_ID_SET_POLICY 0x0055
#define EZSP_ID_SET_SOURCE_ROUTE_DISCOVERY_MODE 0x005A
#define EZSP_ID_SET_MULTICAST_TABLE_ENTRY 0x0064
#define EZSP_ID_SET_INITIAL_SECURITY_STATE 0x0068
#define EZSP_ID_GET_KEY 0x006A
#define EZSP_ID_CLEAR_TRANSIENT_LINK_KEYS 0x006B
#define EZSP_ID_ERASE_KEY_TABLE_ENTRY 0x0076
#define EZSP_ID_GET_VALUE 0x00AA
#define EZSP_ID_SET_VALUE 0x00AB
#define EZSP_ID_ADD_TRANSIENT_LINK_KEY 0x00AF
#define EZSP_ID_CLEAR_KEY_TABLE 0x00B1
#define EZSP_ID_IMPORT_TRANSIENT_KEY 0x0111
#define EZSP_ID_EXPORT_KEY 0x0114

#define ASH_ACK 0x80 // | ack number
#define ASH_NAK 0xA0 // | ack number
#define ASH_RST 0xC0
#define ASH_RSTACK 0xC1
#define ASH_ERROR 0xC2
#define ASH_WIRE_MAX (ASH_MAX_DATA * 2 + 8) // worst case escaped frame

static inline bool ash_is_data(const uint8_t ctrl) { return ctrl < ASH_ACK; }
static inline uint8_t ash_frm(uint8_t ctrl) { return (uint8_t)((ctrl >> 4) & 7); } // frame number of a data frame
static inline uint8_t ash_ackn(uint8_t ctrl) { return (uint8_t)(ctrl & 7); }

// ASH control byte + body -> randomized, CRC'd, stuffed frame with the terminating flag. 0 = too long.
size_t ash_encode(uint8_t ctrl, const uint8_t *body, size_t len, uint8_t *out, size_t out_sz);

// EZSP frame body after the ASH control byte, before randomization: [seq][fcLo=0][fcHi=1][id le16][data];
// legacy (only the version probe): [seq][0][id]. Returns the body length.
static inline size_t ezsp_frame(uint8_t seq, uint16_t id, const uint8_t *d, size_t len, bool legacy, uint8_t *out)
{
    out[0] = seq;
    size_t h;
    if (legacy) {
        out[1] = 0;
        out[2] = (uint8_t)id;
        h = 3;
    } else {
        out[1] = 0x00;
        out[2] = 0x01;
        out[3] = (uint8_t)id;
        out[4] = (uint8_t)(id >> 8);
        h = 5;
    }
    if (len)
        memcpy(out + h, d, len);
    return h + len;
}

typedef void (*ash_frame_cb)(const ash_frame_t *f, void *arg);
typedef struct {
    uint8_t buf[ASH_MAX_DATA + 3]; // control byte + payload + CRC
    uint16_t n;
    bool esc;
    uint32_t crc_err, bad, skipped; // crc_err: CRC mismatch (answer with NAK), bad: malformed, skipped: noise
} ash_parser_t;

void ash_parser_reset(ash_parser_t *p);
// Calls cb for every valid frame: data frames (body still randomized), RSTACK (body = ASH version + reset
// code), ERROR, and ACK / NAK (len 0).
void ash_parser_feed(ash_parser_t *p, const uint8_t *d, size_t len, ash_frame_cb cb, void *arg);
