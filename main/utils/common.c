#include "common.h"
#include "chip.h"

int map(int x, int in_min, int in_max, int out_min, int out_max)
{
    return (out_max - out_min) * (x - in_min) / (in_max - in_min) + out_min;
}

float mapf(float x, float in_min, float in_max, float out_min, float out_max)
{
    return (out_max - out_min) * (x - in_min) / (in_max - in_min) + out_min;
}

const char *get_chip_model()
{
    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);

    if (chip_info.model == CHIP_ESP32)
    {
        uint8_t pkg_ver = esp_efuse_get_pkg_ver();
        switch (pkg_ver)
        {
        case 0:
            return "ESP32-D0WDQ6";
        case 1:
            return "ESP32-D0WDQ5";
        case 2:
            return "ESP32-D2WDQ5";
        case 4:
            return "ESP32-PICO-D4";
        case 5:
            return "ESP32-PICO-V3";
        case 6:
            return "ESP32-PICO-V3-02";
        case 7:
            return "ESP32-SOLO-1";
        case 8:
            return "ESP32-MINI-1";
        case 9:
            return "ESP32-MINI-1-02";
        default:
            return "Unknown";
        }
    }
    return chip_family();
}
