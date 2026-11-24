// Host unit test for main/utils/logic.h:  cc -I main -o /tmp/logic_test tools/test/logic_test.c && /tmp/logic_test
#include <assert.h>
#include "utils/logic.h"

int main(void)
{
    // button
    assert(btn_classify_release(10) == BTN_NONE);
    assert(btn_classify_release(50) == BTN_CLICK);
    assert(btn_classify_release(2999) == BTN_CLICK);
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
    puts("logic_test: all passed");
    return 0;
}
