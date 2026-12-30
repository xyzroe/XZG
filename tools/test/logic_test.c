// Host unit test for main/utils/logic.h:  cc -I main -o /tmp/logic_test tools/test/logic_test.c && /tmp/logic_test
#include <assert.h>
#include "utils/logic.h"

static bool modes(int u1, int u2, int p1, int p2, int on, int radio, int w1, int w2)   // on, radio: bit 0 = UART1
{
    int out[2];
    port_modes_pick((int[]){u1, u2}, (int[]){p1, p2}, (bool[]){on & 1, on >> 1}, (bool[]){radio & 1, radio >> 1}, out);
    return out[0] == w1 && out[1] == w2;
}

int main(void)
{
    // board picked from the list: the port modes of the user stay
    assert(modes(2, 0, -1, -1, 1, 1, 2, 0));   // Olizig with local Zigbee
    assert(modes(1, 0, -1, -1, 1, 1, 1, 0) && modes(0, 0, -1, -1, 1, 1, 0, 0));
    assert(modes(0, 0, 2, -1, 1, 1, 2, 0) && modes(1, 0, 2, -1, 1, 1, 2, 0));   // Thread BR brings its own mode 2
    assert(modes(2, 0, 0, -1, 1, 1, 0, 0));
    assert(modes(2, 0, -1, -1, 0, 0, 0, 0) && modes(2, 0, -1, -1, 1, 0, 0, 0));   // T-ETH-Lite: no pins; raw role
    assert(modes(1, 0, -1, -1, 1, 0, 1, 0));   // USB needs no radio role
    assert(modes(0, 2, 2, -1, 3, 3, 2, 0) && modes(2, 0, -1, 2, 3, 3, 0, 2));   // one local port: the profile's
    assert(modes(1, 2, -1, -1, 3, 3, 1, 2) && modes(0, 2, -1, -1, 1, 3, 0, 0));
    // autodetect: the board selected before wins among the matches
    const char *c[] = {"LilyZig", "Olizig", "TubesZB-poe"};
    assert(board_pick(c, 3, "Olizig") == 1 && board_pick(c, 3, "LilyZig") == 0 && board_pick(c, 3, "UZG-01") == 0);
    assert(board_pick(c, 3, "") == 0 && board_pick(c, 3, NULL) == 0 && board_pick(c, 0, "Olizig") == -1);
    // ... and a profile with working Ethernet is not lost
    assert(board_keep_old(true, false, false, true) && board_keep_old(true, false, false, false));   // nothing matched (own board, radio or PHY silent)
    assert(board_keep_old(true, true, false, true));   // the found one has no (working) Ethernet, the old one has
    assert(!board_keep_old(true, true, true, true) && !board_keep_old(true, true, true, false) && !board_keep_old(true, true, false, false));
    assert(!board_keep_old(false, false, false, false) && !board_keep_old(false, true, false, false));   // new device
    // button
    assert(btn_classify_release(10) == BTN_NONE);
    assert(btn_classify_release(50) == BTN_CLICK);
    assert(btn_classify_release(999) == BTN_CLICK);
    assert(btn_classify_release(1000) == BTN_LONG);
    assert(btn_classify_release(2999) == BTN_LONG);
    assert(btn_classify_release(3000) == BTN_HOLD3);
    assert(btn_classify_release(4999) == BTN_HOLD3);
    assert(btn_classify_release(5000) == BTN_HOLD5);
    // LED
    assert(!led_level(LED_OFF, 0) && led_level(LED_ON, 123));
    assert(led_level(LED_BLINK_1Hz, 0) && led_level(LED_BLINK_1Hz, 799) && !led_level(LED_BLINK_1Hz, 800) && led_level(LED_BLINK_1Hz, 1000));
    assert(!led_level(LED_FLASH_1Hz, 0) && led_level(LED_FLASH_1Hz, 900));
    assert(led_level(LED_BLINK_3Hz, 0) && !led_level(LED_BLINK_3Hz, 270) && led_level(LED_BLINK_3Hz, 367) && !led_level(LED_BLINK_3Hz, 640));
    // night window
    int s, e;
    assert(tz_parse_hhmm("22:00", &s) && s == 1320 && tz_parse_hhmm("07:30", &e) && e == 450);
    assert(!tz_parse_hhmm("24:00", &s) && !tz_parse_hhmm("x", &s) && !tz_parse_hhmm(NULL, &s));
    assert(tz_in_window(23 * 60, s = 1320, e = 450) && tz_in_window(0, s, e) && tz_in_window(449, s, e));
    assert(!tz_in_window(450, s, e) && !tz_in_window(12 * 60, s, e) && !tz_in_window(1319, s, e) && tz_in_window(1320, s, e));
    assert(tz_in_window(600, 540, 1020) && !tz_in_window(1020, 540, 1020) && !tz_in_window(100, 540, 1020));
    assert(!tz_in_window(100, 600, 600));
    // Wi-Fi TX power: a missing key (old config / backup) stays at the driver default
    assert(wifi_pwr_norm(false, 8) == 0 && wifi_pwr_norm(true, 0) == 0 && wifi_pwr_norm(true, 8) == 8);
    assert(wifi_pwr_norm(true, 2) == 2 && wifi_pwr_norm(true, 20) == 20 && wifi_pwr_norm(true, 1) == 0 && wifi_pwr_norm(true, 21) == 0 && wifi_pwr_norm(true, -5) == 0);
    puts("logic_test: all passed");
    return 0;
}
