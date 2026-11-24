#ifndef PER_H
#define PER_H

#include "config.h"

// Button, LEDs, night mode.
// Button (idle level = btnPlr): held at boot 2 s -> factory reset; click -> LEDs on/off;
// hold 3 s (release) -> toggle USB/network mode; hold 5 s -> Zigbee module into BSL.
void per_start(const MistConfig *m);
void per_led_set(LED_t led, LEDMode mode);
void per_apply_config(void);               // re-read disableLedUSB/disableLedPwr from systemCfg
void per_night(bool active);               // night mode: all LEDs off
void per_socket_clients(int n);            // power LED shows bridge client presence
bool per_leds_enabled(void);               // LEDs not disabled by click / night mode
bool per_night_active(void);
bool per_led_on(LED_t led);                // level actually driven (after disable/night)

#endif // PER_H
