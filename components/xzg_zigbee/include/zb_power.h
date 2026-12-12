#pragma once
// Power source exactly as homed-service-zigbee (device.h batteryPowered, zcl.h POWER_SOURCE_*):
// the raw Basic 0x0000 attr 0x0007 byte is stored as-is (bit7 = secondary battery backup);
// mains = (ps & 0x7F) is 0x01 (mains) or 0x04 (DC); 0x00 = not read/unknown; anything else counts as battery.
// No fallback by logical type, node descriptor or announce capability (homed does not use them).
#include <stdint.h>
#include <stdbool.h>
#define ZB_PS_UNKNOWN 0x00
#define ZB_PS_MAINS 0x01
#define ZB_PS_BATTERY 0x03
#define ZB_PS_DC 0x04
static inline bool zb_ps_battery(uint8_t ps) { ps &= 0x7F; return ps != ZB_PS_MAINS && ps != ZB_PS_DC; }
// API value: "unknown" only while nothing was learned (0x00), otherwise homed's batteryPowered() split
static inline const char *zb_ps_name(uint8_t ps) { return !ps ? "unknown" : zb_ps_battery(ps) ? "battery" : "mains"; }
