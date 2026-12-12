// Zigbee trace: runtime-adjustable debug output for the local coordinator (goes to the
// normal ESP log, hence to all netlog sinks). Level is stored in NVS (key "zbLogLvl").
//   0 = off, 1 = events (join/leave/rejoin/parent, ZDO/ZCL rx summary, tx errors, timeouts,
//   availability), 2 = frames (+ every MT frame in/out, hex truncated).
// Rate-limited (token bucket) so a busy network cannot flood the log sinks; dropped lines
// are counted and reported on the next line that gets through.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ZB_TR_OFF 0
#define ZB_TR_EVENTS 1
#define ZB_TR_FRAMES 2
#define ZB_TR_DEFAULT ZB_TR_EVENTS
#define ZB_TR_HEX_MAX 32 // bytes of payload shown per frame

uint8_t zb_trace_level(void);
bool zb_trace_set(uint8_t level, bool persist); // false: invalid level or NVS write failed
uint32_t zb_trace_dropped(void);
void zb_trace_ev(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void zb_trace_frame(char dir, uint16_t cmd, const uint8_t *d, uint8_t len);
// formats "<hex>[..+N]" into out; returns out (exposed for host tests)
char *zb_trace_hex(char *out, size_t out_sz, const uint8_t *d, unsigned len, unsigned max);
const char *zb_trace_txerr(uint8_t status); // name of an AF_DATA_CONFIRM / MAC / NWK status
