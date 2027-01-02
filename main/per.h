#ifndef PER_H
#define PER_H

#include "config.h"
#include "utils/led_logic.h"

// Button, LEDs, night mode.
// Button (idle level = btnPlr): held at boot 2 s -> factory reset; click -> LEDs on/off;
// hold 3 s (release) -> toggle USB/network mode; hold 5 s -> Zigbee module into BSL.
void per_start(const MistConfig *m);
void per_led_set(LED_t led, LEDMode mode); // manual mode, or identify (LED_BLINK_5T/1T); RGB: only LED 1 (the lamp)
void per_led_find(void);                  // Find device: all LEDs blink 10 s, also at night / disabled
bool per_led_rgb(void);
// Event table (main/utils/led_logic.h): copy out / replace (from the web server; applied at once)
void per_led_table(uint8_t rows[LED_EV_COUNT]);
void per_led_table_set(const uint8_t rows[LED_EV_COUNT]);
void per_led_load(void);                  // table from ledCfg (NVS group) for the current LED type
uint32_t per_led_events(void);            // bit mask of the events this build / board has
void per_apply_config(void);               // re-read disableLedPwr/disableLedUSB/disableLed3 from systemCfg
void per_night(bool active);               // night mode: all LEDs off
void per_socket_clients(int n);            // power LED shows bridge client presence
bool per_night_active(void);
bool per_led_on(LED_t led);                // level actually driven (after disable/night); POWER_LED, MODE_LED, LED_3

#endif // PER_H
