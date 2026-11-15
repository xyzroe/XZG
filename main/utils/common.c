#include "common.h"

int map(int x, int in_min, int in_max, int out_min, int out_max)
{
    return (out_max - out_min) * (x - in_min) / (in_max - in_min) + out_min;
}

float mapf(float x, float in_min, float in_max, float out_min, float out_max)
{
    return (out_max - out_min) * (x - in_min) / (in_max - in_min) + out_min;
}

/*******************************************************************************
#                                                                              #
# Using the ESP32 as (coarse) thermometer, an idea on how to replace           #
# temprature_sens_read()                                                       #
#                                                                              #
# Copyright (C) 2021 Tom Stöveken                                              #
#                                                                              #
# This program is free software; you can redistribute it and/or modify         #
# it under the terms of the GNU General Public License as published by         #
# the Free Software Foundation; version 2 of the License.                      #
#                                                                              #
# This program is distributed in the hope that it will be useful,              #
# but WITHOUT ANY WARRANTY; without even the implied warranty of               #
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the                #
# GNU General Public License for more details.                                 #
#                                                                              #
# You should have received a copy of the GNU General Public License            #
# along with this program; if not, write to the Free Software                  #
# Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA    #
#                                                                              #
********************************************************************************/

float readTemp1(bool printRaw)
{
    uint64_t value = 0;
    int rounds = 100;

    for (int i = 1; i <= rounds; i++)
    {
        value += rtc_clk_cal_ratio(CLK_CAL_RTC_SLOW, 100);
        vTaskDelay(pdMS_TO_TICKS(10)); // Замените yield() на vTaskDelay для ESP-IDF
    }
    value /= (uint64_t)rounds;

    if (printRaw)
    {
        ESP_LOGI("readTemp1", "raw value is: %llu", value);
    }

    float temperature = ((float)value - M1_CALPOINT1_RAW) * (M1_CALPOINT2_CELSIUS - M1_CALPOINT1_CELSIUS) / (M1_CALPOINT2_RAW - M1_CALPOINT1_RAW) + M1_CALPOINT1_CELSIUS;
    return temperature;
}

float readTemp2(bool printRaw)
{
    uint64_t value = rtc_time_get();
    vTaskDelay(pdMS_TO_TICKS(100));
    value = (rtc_time_get() - value);

    if (printRaw)
    {
        ESP_LOGI("readTemp2", "raw value is: %llu", value);
    }

    float temperature = ((float)value * 10.0 - M2_CALPOINT1_RAW) * (M2_CALPOINT2_CELSIUS - M2_CALPOINT1_CELSIUS) / (M2_CALPOINT2_RAW - M2_CALPOINT1_RAW) + M2_CALPOINT1_CELSIUS;
    return temperature;
}

void init_temp_sensor()
{
    // Настройка частоты RTC
    rtc_clk_slow_freq_set(RTC_SLOW_FREQ_RTC);
    rtc_clk_fast_freq_set(RTC_FAST_FREQ_XTALD4);

    // Чтение частоты CPU
    rtc_cpu_freq_config_t freq_config;
    rtc_clk_cpu_freq_get_config(&freq_config);
    ESP_LOGI("CPU Frequency", "%d -- %lu -- %lu", (int)rtc_clk_slow_freq_get(), rtc_clk_slow_freq_get_hz(), freq_config.freq_mhz);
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
    else if (chip_info.model == CHIP_ESP32S2)
    {
        return "ESP32-S2";
    }
    else if (chip_info.model == CHIP_ESP32S3)
    {
        return "ESP32-S3";
    }
    else if (chip_info.model == CHIP_ESP32C3)
    {
        return "ESP32-C3";
    }
    else if (chip_info.model == CHIP_ESP32H2)
    {
        return "ESP32-H2";
    }
    else
    {
        return "Unknown";
    }
}