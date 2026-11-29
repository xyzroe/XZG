#ifndef RADIO_PARSE_H
#define RADIO_PARSE_H

// Pure radio protocol helpers (no ESP-IDF), unit-tested on the host:
//   cc -I main -o /tmp/radio_test tools/test/radio_test.c && /tmp/radio_test
// Ported from XZG-MT web-page/src/tools/ti.ts (ZNP SYS_VERSION, ROM BSL chip description) and
// sl.ts / sl-version-info.ts / utils/crc.ts (ASH framing, EZSP VERSION_INFO).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// ---------- TI Z-Stack ZNP ----------

typedef struct
{
  uint8_t transport, product, major, minor, maint;
  uint32_t rev; // CodeRevision (Z-Stack build date, e.g. 20260102); 0 = not reported
  bool has_rev;
} znp_version_t;

// SYS_VERSION SRSP payload: [transportRev, product, major, minor, maint, rev(u32 LE)]. false if too short.
static inline bool znp_parse_version(const uint8_t *p, int n, znp_version_t *v)
{
  memset(v, 0, sizeof(*v));
  if (!p || n < 5)
  {
    return false;
  }
  v->transport = p[0];
  v->product = p[1];
  v->major = p[2];
  v->minor = p[3];
  v->maint = p[4];
  if (n >= 9)
  {
    v->rev = (uint32_t)p[5] | ((uint32_t)p[6] << 8) | ((uint32_t)p[7] << 16) | ((uint32_t)p[8] << 24);
    v->has_rev = true;
  }
  return true;
}

// MT frame FCS = XOR of len, cmd0, cmd1, payload.
static inline uint8_t mt_fcs(const uint8_t *b, size_t n)
{
  uint8_t x = 0;
  for (size_t i = 0; i < n; i++)
  {
    x ^= b[i];
  }
  return x;
}

// ---------- TI ROM BSL ----------

// BSL packet checksum = sum of the content bytes (mod 256).
static inline uint8_t bsl_checksum(const uint8_t *b, size_t n)
{
  uint8_t s = 0;
  for (size_t i = 0; i < n; i++)
  {
    s = (uint8_t)(s + b[i]);
  }
  return s;
}

// Chip id packet (4 bytes, GET_CHIP_ID) -> family. CC2538: 0000b964/0000b965, CC26x4 (M33): 120af000.
typedef enum
{
  TI_FAM_CC26XX = 0,
  TI_FAM_CC2538,
  TI_FAM_CC26X4,
} ti_family_t;

static inline ti_family_t ti_family(const uint8_t id[4])
{
  if (id[0] == 0x00 && id[1] == 0x00 && id[2] == 0xb9 && (id[3] == 0x64 || id[3] == 0x65))
  {
    return TI_FAM_CC2538;
  }
  if (id[0] == 0x12 && id[1] == 0x0a && id[2] == 0xf0 && id[3] == 0x00)
  {
    return TI_FAM_CC26X4;
  }
  return TI_FAM_CC26XX; // cc2538-bsl treats unknown ids as CC26xx/CC13xx
}

// ICEPICK DEVICE_ID word (LE bytes) -> wafer id / PG revision.
static inline uint32_t ti_wafer_id(const uint8_t dev[4])
{
  return ((((uint32_t)(dev[3] & 0x0f) << 16) | ((uint32_t)dev[2] << 8) | (dev[1] & 0xf0)) >> 4);
}
static inline uint8_t ti_pg_rev(const uint8_t dev[4]) { return (uint8_t)((dev[3] & 0xf0) >> 4); }

// ti.ts getChipDescription(): chip id packet + wafer id + PG rev + TESXT mode_cfg byte -> model name.
static inline void ti_chip_model(const uint8_t id[4], uint32_t wafer, uint8_t pg, uint8_t mode_cfg, char *out,
                                 size_t size)
{
  uint16_t chip = (uint16_t)((id[0] << 8) | id[1]);
  const char *m = NULL;
  if (ti_family(id) == TI_FAM_CC2538)
    m = "CC2538";
  else if (chip == 0x1202 && wafer == 0xbb77 && pg == 1)
    m = "CC2652P7";
  else if (chip == 0x1282 && wafer == 0xbb77 && pg == 1)
    m = "CC1352P7";
  else if (chip == 0x3202 && wafer == 0xbb41 && pg == 3 && mode_cfg == 0xc1)
    m = "CC2652P2_launchpad";
  else if (chip == 0x3202 && wafer == 0xbb41 && pg == 3 && mode_cfg == 0xfa)
    m = "CC2652P2_other";
  else if (chip == 0x3202 && wafer == 0xbb41 && pg == 3)
    m = "CC2652P2";
  else if (chip == 0x3102 && wafer == 0xbb41 && pg == 3)
    m = "CC2652RB";
  if (m)
    snprintf(out, size, "%s", m);
  else
    snprintf(out, size, "Unknown (C:%X,W:%X,P:%X,M:%X)", (unsigned)chip, (unsigned)wafer, (unsigned)pg,
             (unsigned)mode_cfg);
}

// CC26x4 (Cortex-M33): ti.ts readM33DeviceInfo / CC2674P10_PROFILE (FCFG ICEPICK + REVISION words).
static inline void ti_m33_model(const uint8_t dev[4], const uint8_t revision[4], char *out, size_t size)
{
  uint32_t wafer = ti_wafer_id(dev);
  uint8_t pg = ti_pg_rev(dev);
  int gen = pg == 0 ? 1 : pg == 1 ? 2 : pg + 1;
  int minor = revision[0] == 0xff ? 0 : revision[0];
  if (wafer == 0xbb78)
    snprintf(out, size, "CC2674P10 PG%d.%d", gen, minor);
  else
    snprintf(out, size, "CC26x4 (W:%X)", (unsigned)wafer);
}

// ---------- Silabs ASH / EZSP ----------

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

// sl-version-info.ts parseVersionInfoBuild(): getValue(VERSION_INFO) reply -> build number, -1 on error.
static inline int ezsp_version_info_build(const uint8_t *r, int n, int proto)
{
  int ss = proto < 0x0e ? 1 : 4;
  if (n < ss + 1)
    return -1;
  for (int i = 0; i < ss; i++)
    if (r[i] != 0)
      return -1;
  int vl = r[ss], off = ss + 1;
  if (vl < 7 || n < off + vl)
    return -1;
  return r[off] | (r[off + 1] << 8);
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

#endif // RADIO_PARSE_H
