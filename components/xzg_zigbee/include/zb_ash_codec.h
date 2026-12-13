#pragma once
// Silicon Labs ASH framing and EZSP frame split primitives (pure C, no ESP-IDF; host-testable).
// Shared by adapter/ash.c, adapter/ezsp.c and the host application (main/utils/radio_parse.h includes it).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define ASH_FLAG 0x7e
#define ASH_ESCAPE 0x7d
#define ASH_XON 0x11
#define ASH_XOFF 0x13
#define ASH_SUBSTITUTE 0x18
#define ASH_CANCEL 0x1a

// CRC-16-CCITT (poly 0x1021, init 0xFFFF, no reflection, no final XOR); ASH sends it big-endian.
static inline uint16_t ash_crc16(const uint8_t *d, size_t n)
{
  uint16_t crc = 0xffff;
  for (size_t i = 0; i < n; i++)
  {
    crc ^= (uint16_t)(d[i] << 8);
    for (int j = 0; j < 8; j++)
    {
      crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
  }
  return crc;
}

// Data field randomization: XOR with the LFSR sequence (seed 0x42, taps 0xB8); involutive.
static inline void ash_randomize(uint8_t *d, size_t n)
{
  uint8_t r = 0x42;
  for (size_t i = 0; i < n; i++)
  {
    d[i] ^= r;
    r = (r & 1) ? (uint8_t)((r >> 1) ^ 0xb8) : (uint8_t)(r >> 1);
  }
}

static inline bool ash_reserved(uint8_t b)
{
  return b == ASH_FLAG || b == ASH_ESCAPE || b == ASH_XON || b == ASH_XOFF || b == ASH_SUBSTITUTE ||
         b == ASH_CANCEL;
}

// Build a complete ASH frame: body (control + data) + CRC, byte-stuffed, terminated by FLAG.
// Returns the output length or -1 when `out` is too small.
static inline int ash_build(const uint8_t *body, size_t n, uint8_t *out, size_t max)
{
  size_t o = 0;
  uint16_t crc = ash_crc16(body, n);
  for (size_t i = 0; i < n + 2; i++)
  {
    uint8_t b = i < n ? body[i] : (i == n ? (uint8_t)(crc >> 8) : (uint8_t)(crc & 0xff));
    if (o + 3 > max)
      return -1;
    if (ash_reserved(b))
    {
      out[o++] = ASH_ESCAPE;
      out[o++] = b ^ 0x20;
    }
    else
    {
      out[o++] = b;
    }
  }
  out[o++] = ASH_FLAG;
  return (int)o;
}

// Unstuff in place (bytes between two flags) and check the CRC. Returns the body length (without CRC) or -1.
static inline int ash_unstuff_check(uint8_t *d, size_t n)
{
  size_t o = 0;
  bool esc = false;
  for (size_t i = 0; i < n; i++)
  {
    if (esc)
    {
      d[o++] = d[i] ^ 0x20;
      esc = false;
    }
    else if (d[i] == ASH_ESCAPE)
      esc = true;
    else
      d[o++] = d[i];
  }
  if (esc || o < 3)
    return -1;
  uint16_t crc = (uint16_t)((d[o - 2] << 8) | d[o - 1]);
  return ash_crc16(d, o - 2) == crc ? (int)(o - 2) : -1;
}

// EZSP stack version word (BCD nibbles) -> "a.b.c.d"
static inline void ezsp_stack_str(uint16_t v, char *out, size_t size)
{
  snprintf(out, size, "%u.%u.%u.%u", (v >> 12) & 0xf, (v >> 8) & 0xf, (v >> 4) & 0xf, v & 0xf);
}

// Split an EZSP response frame (derandomized ASH data field) into frame id + body.
// Extended (v8+): [seq, fc_lo, fc_hi=0x01, id_lo, id_hi, ...]; legacy: [seq, fc, id, ...].
static inline bool ezsp_split(const uint8_t *p, int n, uint8_t *seq, uint8_t *fc, uint16_t *id, int *body_off)
{
  if (n < 3)
    return false;
  *seq = p[0];
  *fc = p[1];
  if (n >= 5 && p[2] == 0x01)
  {
    *id = (uint16_t)(p[3] | (p[4] << 8));
    *body_off = 5;
  }
  else
  {
    *id = p[2];
    *body_off = 3;
  }
  return true;
}
