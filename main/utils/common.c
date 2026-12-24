#include "common.h"
#include "chip.h"
#include <stdio.h>


const char *get_chip_model()
{
    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);

    if (chip_info.model == CHIP_ESP32)
    {
        // Same table as esptool (esp32.py get_chip_description): pkg_ver from eFuse, single core = S0WD*, rev 3 = -V3
        static char name[24];
        const bool single = chip_info.cores == 1;
        const bool rev3 = chip_info.revision >= 300;
        switch (esp_efuse_get_pkg_ver())
        {
        case 0:
            snprintf(name, sizeof(name), "%s%s", single ? "ESP32-S0WDQ6" : "ESP32-D0WDQ6", rev3 ? "-V3" : "");
            break;
        case 1:
            snprintf(name, sizeof(name), "%s%s", single ? "ESP32-S0WD" : "ESP32-D0WD", rev3 && !single ? "-V3" : "");
            break;
        case 2:
            return "ESP32-D2WD";
        case 4:
            return "ESP32-U4WDH";
        case 5:
            return rev3 ? "ESP32-PICO-V3" : "ESP32-PICO-D4";
        case 6:
            return "ESP32-PICO-V3-02";
        case 7:
            return "ESP32-D0WDR2-V3";
        default:
            return "Unknown";
        }
        return name;
    }
    return chip_family();
}
