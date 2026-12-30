#ifndef LOGIC_H
#define LOGIC_H

// Pure logic without ESP-IDF dependencies (button/LED timing, night window); unit-tested on the host:
//   cc -o /tmp/logic_test tools/test/logic_test.c && /tmp/logic_test
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef enum
{
  LED_OFF,
  LED_ON,
  LED_TOGGLE,
  LED_BLINK_5T,
  LED_BLINK_1T,
  LED_BLINK_1Hz,
  LED_BLINK_3Hz,
  LED_FLASH_1Hz,
  LED_FLASH_3Hz
} LEDMode;

typedef enum
{
  BTN_NONE,
  BTN_CLICK,
  BTN_HOLD3,
  BTN_HOLD5,
  BTN_LONG // 1 s .. 3 s: automation trigger press "long" (the built-in LED toggle treats it like a click)
} btn_event_t;

// What a button release means after being held held_ms.
static inline btn_event_t btn_classify_release(uint32_t held_ms)
{
  if (held_ms >= 5000)
    return BTN_HOLD5;
  if (held_ms >= 3000)
    return BTN_HOLD3;
  if (held_ms >= 1000)
    return BTN_LONG;
  if (held_ms >= 50)
    return BTN_CLICK;
  return BTN_NONE;
}

// Logical LED state t ms after the mode started (periodic modes; BLINK = mostly on, FLASH = mostly off).
static inline bool led_level(LEDMode mode, uint32_t t)
{
  switch (mode)
  {
  case LED_ON:
    return true;
  case LED_BLINK_1Hz:
    return (t % 1000) < 800;
  case LED_FLASH_1Hz:
    return (t % 1000) >= 800;
  case LED_BLINK_3Hz: // three 267 ms on + 100 ms off pulses, then a gap-less repeat (1100 ms cycle)
    return ((t % 1100) % 367) < 267;
  case LED_FLASH_3Hz:
    return !(((t % 1100) % 367) < 267);
  default:
    return false;
  }
}

// "HH:MM" -> minutes since midnight
static inline bool tz_parse_hhmm(const char *s, int *minutes)
{
  int h, m;
  if (!s || sscanf(s, "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59)
    return false;
  *minutes = h * 60 + m;
  return true;
}

// Night window [start, end) in minutes; may wrap midnight; start == end -> never.
static inline bool tz_in_window(int now, int start, int end)
{
  if (start == end)
    return false;
  if (start < end)
    return now >= start && now < end;
  return now >= start || now < end;
}

// UART port modes (port_mode_t: 0 network, 1 USB, 2 local Zigbee) after another board profile was applied.
// user: modes before; prof: "mode" of the profile, -1 = it has none; on: port has pins; radio: port has a radio role.
// The profile wins where it says something, else the user's mode stays. A mode the port cannot do, or one that the
// other port has now (USB and local exist once), falls back to network.
static inline void port_modes_pick(const int user[2], const int prof[2], const bool on[2], const bool radio[2], int out[2])
{
  for (int i = 0; i < 2; i++)
  {
    out[i] = prof[i] >= 0 ? prof[i] : user[i];
    if (!on[i] || (out[i] == 2 && !radio[i]))
      out[i] = 0;
  }
  if (out[0] && out[0] == out[1])
    out[prof[1] >= 0 && prof[0] < 0 ? 0 : 1] = 0;
}

// Board autodetect: which of the matching profiles is taken. Several boards share all probed properties, so the board that
// was selected before wins when it is one of them; else the first match. -1 = no match.
static inline int board_pick(const char *const cands[], int n, const char *prev)
{
  for (int i = 0; prev && prev[0] && i < n; i++)
    if (strcmp(cands[i], prev) == 0)
      return i;
  return n > 0 ? 0 : -1;
}

// Guard of "detect again": true = keep the old profile (settings the user had) instead of the detected one.
// had: there was a profile; found: a board matched; newPhy / oldPhy: the PHY answers with the Ethernet settings of that
// profile (false = it has none). Nothing found never wipes a profile; a found one without working Ethernet loses to an old one with it.
static inline bool board_keep_old(bool had, bool found, bool newPhy, bool oldPhy)
{
  return had && (!found || (!newPhy && oldPhy));
}

// Wi-Fi TX power (networkCfg.wifiPwr, dBm): 0 = driver default; 2..20 kept, anything else (missing key, junk) = 0.
static inline int wifi_pwr_norm(bool present, int dbm)
{
  return present && dbm >= 2 && dbm <= 20 ? dbm : 0;
}

#endif // LOGIC_H
