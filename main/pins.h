#ifndef PINS_H
#define PINS_H

#include "config.h"
#include "cJSON.h"

// All GPIOs of the hardware profile, one table (pins.c). Defaults, stored / boards.json form, Hardware page and the pin
// check all walk it: a new pin = its field in ThisConfigStruct + one row there (+ its list in hardware.html).

void pins_clear(ThisConfigStruct *c);                          // every pin = not connected
void pins_from_json(ThisConfigStruct *c, const cJSON *obj);    // board entry / hw-config; an absent key keeps the value
void pins_to_json(const ThisConfigStruct *c, cJSON *obj);      // into its "eth", "uart1", "uart2", "misc" objects
void pins_free_uart_sel(ThisConfigStruct *c);                 // another pin has the UART mux GPIO = mux pin not set
const char *pins_form_field(ThisConfigStruct *c, int i, gpio_num_t **pin); // form id of pin i = 0.., NULL = end

// Every pin against the chip (exists, flash, PSRAM, input-only) and against every other pin in use. NULL = ok, else the
// text with all problems. `old` = the config in use: what it already has is accepted, so a working board stays savable
const char *pins_check(const ThisConfigStruct *c, const ThisConfigStruct *old);
const char *pins_fatal(const ThisConfigStruct *c);             // only pins that crash the firmware (flash, PSRAM)
// The same check for the web page: {"used":[[pin,id,name]..], "in":[id..], "bad":[{"id","pin","text","new"}..]}
cJSON *pins_check_json(const ThisConfigStruct *c, const ThisConfigStruct *old);

#endif
