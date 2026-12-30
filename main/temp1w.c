#include "temp1w.h"
#include "config.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "onewire_bus.h"
#include "ds18b20.h"

#define TEMP1W_PERIOD_MS 10000

static const char *TAG = "temp1w";
extern SysVarsStruct vars;

static void temp1w_task(void *arg)
{
    onewire_bus_handle_t bus = (onewire_bus_handle_t)arg;
    ds18b20_device_handle_t sensor = NULL;
    ds18b20_config_t cfg = {};

    while (true)
    {
        if (sensor == NULL && ds18b20_new_device_from_bus(bus, &cfg, &sensor) == ESP_OK)
        {
            ESP_LOGI(TAG, "DS18B20 found");
        }
        if (sensor)
        {
            float t;
            if (ds18b20_trigger_temperature_conversion(sensor) == ESP_OK && ds18b20_get_temperature(sensor, &t) == ESP_OK)
            {
                vars.temp1w = t;
                vars.oneWireIs = true;
            }
            else
            {
                ESP_LOGW(TAG, "DS18B20 read failed");
                vars.oneWireIs = false;
                ds18b20_del_device(sensor);
                sensor = NULL;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(TEMP1W_PERIOD_MS));
    }
}

void temp1w_start(gpio_num_t pin)
{
    vars.oneWireIs = false;
    if (pin < 0 || pin >= GPIO_NUM_MAX)
    {
        return;
    }
    onewire_bus_config_t bus_cfg = {.bus_gpio_num = pin, .flags = {.en_pull_up = true}};
    onewire_bus_rmt_config_t rmt_cfg = {.max_rx_bytes = 10};
    onewire_bus_handle_t bus = NULL;
    esp_err_t err = onewire_new_bus_rmt(&bus_cfg, &rmt_cfg, &bus);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "1-Wire bus on GPIO%d failed: %s", pin, esp_err_to_name(err));
        return;
    }
    xTaskCreate(temp1w_task, "temp1w", 3072, bus, 2, NULL);
    ESP_LOGI(TAG, "1-Wire bus on GPIO%d", pin);
}

bool temp1w_get(float *c)
{
    if (!vars.oneWireIs) return false;
    *c = vars.temp1w;
    return true;
}
