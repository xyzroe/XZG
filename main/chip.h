#ifndef CHIP_H
#define CHIP_H

#include "utils/common.h"

// Chip-independent facts about the SoC the firmware runs on (one binary source for all ESP32 family members).
void chip_init(void);
const char *chip_family(void);          // "ESP32", "ESP32-S3", "ESP32-C6", ...
bool chip_temperature(float *celsius);  // false when the chip has no usable internal sensor
cJSON *chip_info_json(void);            // family, model, features, usable GPIOs (for the web UI)

#endif // CHIP_H
