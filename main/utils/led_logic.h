#ifndef LED_LOGIC_H
#define LED_LOGIC_H

// Pure LED event-table logic (#420, docs/HW_SETTINGS_DESIGN.md sections 4-5). No ESP-IDF; unit-tested on the host:
//   cc -std=c11 -Wall -Wextra -I main -o /tmp/led_logic_test tools/test/led_logic_test.c && /tmp/led_logic_test
//
// Row byte = leds | pattern << 3: bits 0-2 = LED 1/2/3 (green/blue/red in RGB mode), bits 3-6 = pattern, bit 7 = 0.
// Blob `ledCfg`: [0] version 1, [1] bit 0 = table made for RGB, [2] rows n (1-32), [3] reserved (0), [4..4+n-1] rows.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "utils/logic.h"

// Event ids = position in the blob, append-only.
enum
{
  LED_EV_POWER = 0,   // powered on (always active)
  LED_EV_CLIENT = 1,  // network client connected
  LED_EV_USB = 2,     // a UART in USB mode
  LED_EV_BTN3 = 3,    // button held 3 s
  LED_EV_BTN5 = 4,    // button held 5 s
  LED_EV_FLASH = 5,   // update or radio flashing
  LED_EV_NONET = 6,   // no network
  LED_EV_AP = 7,      // access point on
  LED_EV_PAIRING = 8, // Zigbee pairing open
  LED_EV_MQTT = 9,    // MQTT connected
  LED_EV_VPN = 10,    // VPN connected
  LED_EV_COUNT = 11
};

enum
{
  LED_PT_OFF = 0,
  LED_PT_ON = 1,
  LED_PT_SLOW_BLINK = 2,
  LED_PT_SLOW_FLASH = 3,
  LED_PT_FAST_BLINK = 4,
  LED_PT_FAST_FLASH = 5,
  LED_PT_COUNT = 6
};

#define LED_NUM 3
#define LED_CFG_VERSION 1
#define LED_CFG_HDR 4
#define LED_CFG_MAX_ROWS 32
#define LED_CFG_SIZE (LED_CFG_HDR + LED_EV_COUNT) // 15
#define LED_CFG_FLAG_RGB 0x01
#define LED_ROW_UNUSED 0x08 // no LED, pattern "on": one tick is enough to use the row

// Events strongest first (section 4.2).
static const uint8_t LED_EV_BY_PRIO[LED_EV_COUNT] = {
    LED_EV_BTN5, LED_EV_BTN3, LED_EV_FLASH, LED_EV_NONET, LED_EV_AP, LED_EV_PAIRING,
    LED_EV_USB, LED_EV_CLIENT, LED_EV_MQTT, LED_EV_VPN, LED_EV_POWER};

static const uint8_t LED_DEF_IND[LED_EV_COUNT] = {0x11, 0x09, 0x0a, 0x1a, 0x2a, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08};
static const uint8_t LED_DEF_RGB[LED_EV_COUNT] = {0x11, 0x09, 0x0a, 0x1d, 0x2c, 0x2e, 0x1c, 0x1a, 0x1b, 0x08, 0x08};

static inline uint8_t led_row_make(uint8_t leds, uint8_t pattern) { return (uint8_t)((leds & 7) | (pattern & 15) << 3); }
static inline uint8_t led_row_leds(uint8_t row) { return row & 7; }
static inline uint8_t led_row_pattern(uint8_t row) { return (row >> 3) & 15; }
static inline bool led_row_valid(uint8_t row) { return !(row & 0x80) && led_row_pattern(row) < LED_PT_COUNT; }

// 1 = priority 1 (highest) ... LED_EV_COUNT; 0 for an unknown id.
static inline int led_ev_priority(int ev)
{
  for (int i = 0; i < LED_EV_COUNT; i++)
    if (LED_EV_BY_PRIO[i] == ev)
      return i + 1;
  return 0;
}

static inline LEDMode led_pattern_mode(uint8_t pattern)
{
  switch (pattern)
  {
  case LED_PT_ON:
    return LED_ON;
  case LED_PT_SLOW_BLINK:
    return LED_BLINK_1Hz;
  case LED_PT_SLOW_FLASH:
    return LED_FLASH_1Hz;
  case LED_PT_FAST_BLINK:
    return LED_BLINK_3Hz;
  case LED_PT_FAST_FLASH:
    return LED_FLASH_3Hz;
  default:
    return LED_OFF;
  }
}

static inline const uint8_t *led_defaults(bool rgb) { return rgb ? LED_DEF_RGB : LED_DEF_IND; }

static inline void led_table_defaults(uint8_t rows[LED_EV_COUNT], bool rgb)
{
  memcpy(rows, led_defaults(rgb), LED_EV_COUNT);
}

// Result of led_cfg_decode(). On LED_CFG_BAD the caller logs one warning and leaves the stored blob untouched.
typedef enum
{
  LED_CFG_OK = 0,
  LED_CFG_BAD,      // rejected: all defaults (log a warning)
  LED_CFG_MISMATCH, // made for the other mode: defaults of the current mode (no warning needed)
} led_cfg_res_t;

// Blob -> table; always fills rows (defaults where the blob is rejected, per invalid row, or for the other mode).
static inline led_cfg_res_t led_cfg_decode(const uint8_t *buf, size_t len, bool rgb, uint8_t rows[LED_EV_COUNT])
{
  led_table_defaults(rows, rgb);
  if (!buf || len < LED_CFG_HDR || buf[0] != LED_CFG_VERSION)
    return LED_CFG_BAD;
  size_t n = buf[2];
  if (n < 1 || n > LED_CFG_MAX_ROWS || len != LED_CFG_HDR + n)
    return LED_CFG_BAD;
  if (((buf[1] & LED_CFG_FLAG_RGB) != 0) != rgb)
    return LED_CFG_MISMATCH;
  for (int i = 0; i < LED_EV_COUNT; i++)
  {
    if ((size_t)i >= n)
      rows[i] = LED_ROW_UNUSED; // older blob: new rows not used, an update changes nothing
    else if (led_row_valid(buf[LED_CFG_HDR + i]))
      rows[i] = buf[LED_CFG_HDR + i];
    // invalid row keeps its default
  }
  return LED_CFG_OK; // extra rows (n > LED_EV_COUNT) are ignored
}

// Table -> blob; buf must hold LED_CFG_SIZE bytes. Returns the blob size.
static inline size_t led_cfg_encode(const uint8_t rows[LED_EV_COUNT], bool rgb, uint8_t *buf)
{
  buf[0] = LED_CFG_VERSION;
  buf[1] = rgb ? LED_CFG_FLAG_RGB : 0;
  buf[2] = LED_EV_COUNT;
  buf[3] = 0;
  memcpy(buf + LED_CFG_HDR, rows, LED_EV_COUNT);
  return LED_CFG_SIZE;
}

// Table -> lowercase hex; out must hold 2*LED_EV_COUNT+1 bytes.
static inline void led_hex_print(const uint8_t *rows, int n, char *out)
{
  static const char hx[] = "0123456789abcdef";
  for (int i = 0; i < n; i++)
  {
    out[2 * i] = hx[rows[i] >> 4];
    out[2 * i + 1] = hx[rows[i] & 15];
  }
  out[2 * n] = 0;
}

static inline int led_hex_nib(char c)
{
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

// Hex from the web form -> table (API rule: at most the known rows, every row valid, else reject).
// On success rows[0..n-1] are replaced, rows beyond n keep their value; returns n. On error returns -1, rows untouched.
static inline int led_hex_parse(const char *s, uint8_t rows[LED_EV_COUNT])
{
  if (!s)
    return -1;
  size_t len = strlen(s);
  if (len == 0 || len % 2 || len / 2 > LED_EV_COUNT)
    return -1;
  uint8_t tmp[LED_EV_COUNT];
  int n = (int)(len / 2);
  for (int i = 0; i < n; i++)
  {
    int h = led_hex_nib(s[2 * i]), l = led_hex_nib(s[2 * i + 1]);
    if (h < 0 || l < 0)
      return -1;
    tmp[i] = (uint8_t)(h << 4 | l);
    if (!led_row_valid(tmp[i]))
      return -1;
  }
  memcpy(rows, tmp, (size_t)n);
  return n;
}

// Winning event for the given LED bit mask (independent: one LED bit; RGB: 7 = any colour), or -1.
// active: bit ev set = event active (LED_EV_POWER is forced active). Events of modules not in the build are simply never set active.
static inline int led_winner(const uint8_t rows[LED_EV_COUNT], uint32_t active, uint8_t led_mask)
{
  active |= 1u << LED_EV_POWER;
  for (int i = 0; i < LED_EV_COUNT; i++)
  {
    int ev = LED_EV_BY_PRIO[i];
    if ((active & (1u << ev)) && (led_row_leds(rows[ev]) & led_mask))
      return ev;
  }
  return -1;
}

typedef struct
{
  int8_t ev[LED_NUM];      // winning event per LED, -1 = none
  LEDMode mode[LED_NUM];   // mode to run on each LED
} led_state_t;

// Resolve the table for the active events. Independent: per LED. RGB: one winner for the lamp; each channel
// whose colour bit is set runs the winner's pattern, the others are off; all channels share the winner (in phase).
static inline void led_resolve(const uint8_t rows[LED_EV_COUNT], uint32_t active, bool rgb, led_state_t *st)
{
  int w = rgb ? led_winner(rows, active, 7) : -1;
  for (int i = 0; i < LED_NUM; i++)
  {
    int ev = rgb ? w : led_winner(rows, active, (uint8_t)(1u << i));
    st->ev[i] = (int8_t)ev;
    if (ev < 0 || !(led_row_leds(rows[ev]) & (1u << i)))
      st->mode[i] = LED_OFF;
    else
      st->mode[i] = led_pattern_mode(led_row_pattern(rows[ev]));
  }
}

#endif
