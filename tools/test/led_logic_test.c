// Host unit test for main/utils/led_logic.h (#420):
//   cc -std=c11 -Wall -Wextra -I main -o /tmp/led_logic_test tools/test/led_logic_test.c && /tmp/led_logic_test
#include "utils/led_logic.h"
#include <stdio.h>
#include <stdlib.h>

static int fails;
#define CHECK(c)                                                  \
  do                                                              \
  {                                                               \
    if (!(c))                                                     \
    {                                                             \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);         \
      fails++;                                                    \
    }                                                             \
  } while (0)

#define B(e) (1u << (e))

static void hexeq(const uint8_t *rows, const char *want)
{
  char h[2 * LED_EV_COUNT + 1];
  led_hex_print(rows, LED_EV_COUNT, h);
  if (strcmp(h, want))
  {
    printf("FAIL hex %s != %s\n", h, want);
    fails++;
  }
}

static void test_defaults(void)
{
  uint8_t r[LED_EV_COUNT];
  led_table_defaults(r, false);
  hexeq(r, "11090a1a2a080808080808");
  led_table_defaults(r, true);
  hexeq(r, "11090a1d2c2e1c1a1b0808");
  // section 4.5 meaning
  CHECK(led_row_make(1, LED_PT_SLOW_BLINK) == 0x11);
  CHECK(led_row_make(1, LED_PT_ON) == 0x09);
  CHECK(led_row_make(2, LED_PT_ON) == 0x0a);
  CHECK(led_row_make(2, LED_PT_SLOW_FLASH) == 0x1a);
  CHECK(led_row_make(2, LED_PT_FAST_FLASH) == 0x2a);
  CHECK(led_row_make(0, LED_PT_ON) == LED_ROW_UNUSED);
  CHECK(led_row_make(5, LED_PT_SLOW_FLASH) == 0x1d); // yellow = green+red
  CHECK(led_row_make(4, LED_PT_FAST_FLASH) == 0x2c); // red
  CHECK(led_row_make(6, LED_PT_FAST_FLASH) == 0x2e); // magenta = blue+red
  CHECK(led_row_make(4, LED_PT_SLOW_FLASH) == 0x1c);
  CHECK(led_row_make(3, LED_PT_SLOW_FLASH) == 0x1b); // cyan
  for (int i = 0; i < LED_EV_COUNT; i++)
  {
    CHECK(led_row_valid(LED_DEF_IND[i]));
    CHECK(led_row_valid(LED_DEF_RGB[i]));
  }
  CHECK(led_pattern_mode(LED_PT_OFF) == LED_OFF);
  CHECK(led_pattern_mode(LED_PT_ON) == LED_ON);
  CHECK(led_pattern_mode(LED_PT_SLOW_BLINK) == LED_BLINK_1Hz);
  CHECK(led_pattern_mode(LED_PT_SLOW_FLASH) == LED_FLASH_1Hz);
  CHECK(led_pattern_mode(LED_PT_FAST_BLINK) == LED_BLINK_3Hz);
  CHECK(led_pattern_mode(LED_PT_FAST_FLASH) == LED_FLASH_3Hz);
  // priority table is a permutation with the documented order
  CHECK(led_ev_priority(LED_EV_BTN5) == 1 && led_ev_priority(LED_EV_BTN3) == 2 && led_ev_priority(LED_EV_FLASH) == 3);
  CHECK(led_ev_priority(LED_EV_NONET) == 4 && led_ev_priority(LED_EV_AP) == 5 && led_ev_priority(LED_EV_PAIRING) == 6);
  CHECK(led_ev_priority(LED_EV_USB) == 7 && led_ev_priority(LED_EV_CLIENT) == 8 && led_ev_priority(LED_EV_MQTT) == 9);
  CHECK(led_ev_priority(LED_EV_VPN) == 10 && led_ev_priority(LED_EV_POWER) == 11 && led_ev_priority(99) == 0);
}

static void test_blob(void)
{
  uint8_t r[LED_EV_COUNT], o[LED_EV_COUNT], buf[LED_CFG_HDR + LED_CFG_MAX_ROWS + 2];
  for (int rgb = 0; rgb < 2; rgb++)
  {
    for (int i = 0; i < LED_EV_COUNT; i++)
      r[i] = led_row_make((uint8_t)(i % 8), (uint8_t)(i % LED_PT_COUNT));
    CHECK(led_cfg_encode(r, rgb, buf) == 15);
    CHECK(buf[0] == 1 && buf[1] == rgb && buf[2] == 11 && buf[3] == 0);
    CHECK(led_cfg_decode(buf, 15, rgb, o) == LED_CFG_OK);
    CHECK(!memcmp(r, o, LED_EV_COUNT));
    // mode mismatch -> defaults of the current mode
    CHECK(led_cfg_decode(buf, 15, !rgb, o) == LED_CFG_MISMATCH);
    CHECK(!memcmp(o, led_defaults(!rgb), LED_EV_COUNT));
  }
  led_table_defaults(r, false);
  r[5] = 0x21;
  led_cfg_encode(r, false, buf);
  // bad version / size / row count
  buf[0] = 2;
  CHECK(led_cfg_decode(buf, 15, false, o) == LED_CFG_BAD && !memcmp(o, LED_DEF_IND, LED_EV_COUNT));
  buf[0] = 1;
  CHECK(led_cfg_decode(buf, 14, false, o) == LED_CFG_BAD && !memcmp(o, LED_DEF_IND, LED_EV_COUNT));
  CHECK(led_cfg_decode(buf, 16, false, o) == LED_CFG_BAD);
  CHECK(led_cfg_decode(buf, 3, false, o) == LED_CFG_BAD);
  CHECK(led_cfg_decode(NULL, 0, false, o) == LED_CFG_BAD);
  buf[2] = 0;
  CHECK(led_cfg_decode(buf, 4, false, o) == LED_CFG_BAD);
  buf[2] = 33;
  CHECK(led_cfg_decode(buf, 37, false, o) == LED_CFG_BAD);
  buf[2] = 11;
  // bad rows get their default, good rows kept
  buf[4 + 5] = 0x21;
  buf[4 + 1] = 0x80 | 0x09; // bit 7
  buf[4 + 2] = led_row_make(2, 6); // unknown pattern
  CHECK(led_cfg_decode(buf, 15, false, o) == LED_CFG_OK);
  CHECK(o[1] == 0x09 && o[2] == 0x0a && o[5] == 0x21);
  // older blob (n smaller): missing rows unused
  uint8_t old[4 + 5] = {1, 0, 5, 0, 0x11, 0x09, 0x0a, 0x1a, 0x2a};
  CHECK(led_cfg_decode(old, sizeof old, false, o) == LED_CFG_OK);
  hexeq(o, "11090a1a2a080808080808");
  uint8_t oldrgb[4 + 2] = {1, 1, 2, 0, 0x0c, 0x0c};
  CHECK(led_cfg_decode(oldrgb, sizeof oldrgb, true, o) == LED_CFG_OK);
  hexeq(o, "0c0c080808080808080808");
  // newer blob (n larger): extra rows ignored
  uint8_t big[4 + 13];
  led_cfg_encode(r, false, big);
  big[2] = 13;
  big[15] = 0x13;
  big[16] = 0xff;
  CHECK(led_cfg_decode(big, sizeof big, false, o) == LED_CFG_OK && !memcmp(o, r, LED_EV_COUNT));
}

static void test_hex(void)
{
  uint8_t r[LED_EV_COUNT];
  led_table_defaults(r, false);
  CHECK(led_hex_parse("11090a1d2c2e1c1a1b0808", r) == 11);
  CHECK(!memcmp(r, LED_DEF_RGB, LED_EV_COUNT));
  CHECK(led_hex_parse("11090A1A2A080808080808", r) == 11);
  CHECK(!memcmp(r, LED_DEF_IND, LED_EV_COUNT));
  CHECK(led_hex_parse("2c", r) == 1 && r[0] == 0x2c && r[1] == 0x09); // fewer rows: the rest kept
  led_table_defaults(r, false);
  const char *bad[] = {"", "1", "1109x", "zz", "80", "31", "11090a1a2a08080808080808", "0g", NULL};
  for (int i = 0; bad[i]; i++)
    CHECK(led_hex_parse(bad[i], r) == -1);
  CHECK(led_hex_parse(NULL, r) == -1);
  CHECK(!memcmp(r, LED_DEF_IND, LED_EV_COUNT)); // untouched on error
  char h[3];
  uint8_t one = 0x2e;
  led_hex_print(&one, 1, h);
  CHECK(!strcmp(h, "2e"));
}

// The pre-#420 fixed logic (per.c): LED 1 client ? on : 1 Hz blink; LED 2 button 5 s / 3 s / USB.
static void old_modes(bool cli, bool usb, bool b3, bool b5, LEDMode *m1, LEDMode *m2)
{
  *m1 = cli ? LED_ON : LED_BLINK_1Hz;
  *m2 = b5 ? LED_FLASH_3Hz : b3 ? LED_FLASH_1Hz : usb ? LED_ON : LED_OFF;
}

static void test_legacy(void)
{
  uint8_t r[LED_EV_COUNT];
  led_table_defaults(r, false);
  for (int m = 0; m < 16; m++)
  {
    bool cli = m & 1, usb = m & 2, b3 = m & 4, b5 = m & 8;
    uint32_t a = (cli ? B(LED_EV_CLIENT) : 0) | (usb ? B(LED_EV_USB) : 0) | (b3 ? B(LED_EV_BTN3) : 0) | (b5 ? B(LED_EV_BTN5) : 0);
    // the other events never change the independent defaults
    for (int extra = 0; extra < 2; extra++)
    {
      if (extra)
        a |= B(LED_EV_FLASH) | B(LED_EV_NONET) | B(LED_EV_AP) | B(LED_EV_PAIRING) | B(LED_EV_MQTT) | B(LED_EV_VPN);
      led_state_t st;
      led_resolve(r, a, false, &st);
      LEDMode m1, m2;
      old_modes(cli, usb, b3, b5, &m1, &m2);
      CHECK(st.mode[0] == m1);
      CHECK(st.mode[1] == m2);
      CHECK(st.mode[2] == LED_OFF && st.ev[2] == -1);
    }
  }
}

static void test_priority(void)
{
  uint8_t r[LED_EV_COUNT];
  led_state_t st;
  uint32_t all = (1u << LED_EV_COUNT) - 1;
  // every row ticks every LED with a distinct pattern: the top active event wins, removed one by one
  for (int i = 0; i < LED_EV_COUNT; i++)
    r[i] = led_row_make(7, (uint8_t)(1 + i % 5));
  uint32_t a = all;
  for (int k = 0; k < LED_EV_COUNT; k++)
  {
    int want = LED_EV_BY_PRIO[k];
    for (int rgb = 0; rgb < 2; rgb++)
    {
      led_resolve(r, a, rgb, &st);
      for (int l = 0; l < LED_NUM; l++)
        CHECK(st.ev[l] == want && st.mode[l] == led_pattern_mode(led_row_pattern(r[want])));
    }
    a &= ~B(want);
  }
  // power is always active even with an empty mask
  CHECK(led_winner(r, 0, 1) == LED_EV_POWER);

  // independent: each LED picks its own highest ticked row; rows without a tick are skipped
  memset(r, LED_ROW_UNUSED, sizeof r);
  r[LED_EV_POWER] = led_row_make(1, LED_PT_SLOW_BLINK);
  r[LED_EV_VPN] = led_row_make(4, LED_PT_ON);
  r[LED_EV_AP] = led_row_make(2, LED_PT_FAST_FLASH);
  r[LED_EV_NONET] = led_row_make(1, LED_PT_OFF); // "off" keeps LED 1 dark
  led_resolve(r, all, false, &st);
  CHECK(st.ev[0] == LED_EV_NONET && st.mode[0] == LED_OFF);
  CHECK(st.ev[1] == LED_EV_AP && st.mode[1] == LED_FLASH_3Hz);
  CHECK(st.ev[2] == LED_EV_VPN && st.mode[2] == LED_ON);
  led_resolve(r, B(LED_EV_VPN), false, &st);
  CHECK(st.ev[0] == LED_EV_POWER && st.mode[0] == LED_BLINK_1Hz);
  CHECK(st.ev[1] == -1 && st.mode[1] == LED_OFF);
  CHECK(st.ev[2] == LED_EV_VPN);

  // RGB: one winner for the lamp, channels by colour bits, in phase
  led_table_defaults(r, true);
  led_resolve(r, all, true, &st); // button 5 s: red fast flash
  CHECK(st.ev[0] == LED_EV_BTN5 && st.ev[1] == LED_EV_BTN5 && st.ev[2] == LED_EV_BTN5);
  CHECK(st.mode[0] == LED_OFF && st.mode[1] == LED_OFF && st.mode[2] == LED_FLASH_3Hz);
  led_resolve(r, B(LED_EV_BTN3), true, &st); // yellow slow flash
  CHECK(st.mode[0] == LED_FLASH_1Hz && st.mode[1] == LED_OFF && st.mode[2] == LED_FLASH_1Hz);
  led_resolve(r, B(LED_EV_PAIRING) | B(LED_EV_CLIENT), true, &st); // cyan
  CHECK(st.ev[0] == LED_EV_PAIRING && st.mode[0] == LED_FLASH_1Hz && st.mode[1] == LED_FLASH_1Hz && st.mode[2] == LED_OFF);
  led_resolve(r, B(LED_EV_MQTT) | B(LED_EV_VPN), true, &st); // unused rows skipped -> power green blink
  CHECK(st.ev[0] == LED_EV_POWER && st.mode[0] == LED_BLINK_1Hz && st.mode[1] == LED_OFF && st.mode[2] == LED_OFF);
  // RGB with no coloured row -> all off
  memset(r, LED_ROW_UNUSED, sizeof r);
  led_resolve(r, all, true, &st);
  CHECK(st.ev[0] == -1 && st.mode[0] == LED_OFF && st.mode[1] == LED_OFF && st.mode[2] == LED_OFF);
}

int main(void)
{
  test_defaults();
  test_blob();
  test_hex();
  test_legacy();
  test_priority();
  if (fails)
  {
    printf("led_logic_test: %d failed\n", fails);
    return 1;
  }
  puts("led_logic_test: all passed");
  return 0;
}
