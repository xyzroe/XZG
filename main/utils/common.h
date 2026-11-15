#ifndef COMMON_H_
#define COMMON_H_

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>

#include <esp_log.h>
#include <esp_err.h>
#include "esp_system.h"
#include "esp_event.h"

#include <lwip/ip4_addr.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/event_groups.h>

#include "driver/uart.h"
#include "driver/gpio.h"

#include <nvs_flash.h>
#include <nvs.h>

#include "esp_netif.h"
#include "esp_eth_mac.h"
#include "esp_eth_phy.h"
#include "esp_eth_com.h"
#include "esp_eth_netif_glue.h"
#include "esp_eth.h"
#include "esp_timer.h"
#include "esp_efuse.h"

#include <esp_wifi.h>

#include "lwip/err.h"
#include "lwip/sockets.h"
#include "lwip/sys.h"
#include <lwip/netdb.h>

#include "driver/temperature_sensor.h"

// #include <esp_http_client.h>
// #include <esp_littlefs.h>
#include <cJSON.h>

#include "esp_efuse.h"
#include "esp_efuse_table.h"
#include "esp_flash.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"

#define CHECK(x)                  \
    do                            \
    {                             \
        esp_err_t __;             \
        if ((__ = (x)) != ESP_OK) \
            return __;            \
    } while (0)

#define CHECK_ARG(VAL)                  \
    do                                  \
    {                                   \
        if (!(VAL))                     \
            return ESP_ERR_INVALID_ARG; \
    } while (0)

#define CHECK_LOGE(x, msg, ...)                \
    do                                         \
    {                                          \
        esp_err_t __;                          \
        if ((__ = (x)) != ESP_OK)              \
        {                                      \
            ESP_LOGE(TAG, msg, ##__VA_ARGS__); \
            return __;                         \
        }                                      \
    } while (0)

#ifndef MAX
#define MAX(a, b) \
    ({ __typeof__(a) _a = (a); \
      __typeof__(b) _b = (b); \
      _a > _b ? _a : _b; })
#endif

#ifndef MIN
#define MIN(a, b) \
    ({ __typeof__(a) _a = (a); \
      __typeof__(b) _b = (b); \
      _a < _b ? _a : _b; })
#endif

#define LOG_TAG() ({ static char tag[64]; snprintf(tag, sizeof(tag), "%s | %s", pcTaskGetName(NULL), __func__); tag; })

int map(int x, int in_min, int in_max, int out_min, int out_max);

float mapf(float x, float in_min, float in_max, float out_min, float out_max);

#include <stdio.h>
#include <soc/rtc.h>
#include "esp_log.h"
#include <math.h> // Для roundf

#define M1_CALPOINT1_CELSIUS 23.0f
#define M1_CALPOINT1_RAW 128253742.0f
#define M1_CALPOINT2_CELSIUS -20.0f
#define M1_CALPOINT2_RAW 114261758.0f

#define M2_CALPOINT1_CELSIUS 23.0f
#define M2_CALPOINT1_RAW 163600.0f
#define M2_CALPOINT2_CELSIUS -20.0f
#define M2_CALPOINT2_RAW 183660.0f

float readTemp1(bool printRaw);
float readTemp2(bool printRaw);
void init_temp_sensor();

const char *get_chip_model();

#endif /* COMMON_H_ */
