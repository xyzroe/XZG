#include "utils/common.h"
#include <stdio.h>
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_event.h"
#include "esp_eth.h"
#include "esp_netif.h"
#include "driver/gpio.h"
#include "driver/periph_ctrl.h"
#include "driver/timer.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_err.h"
#include "esp_mac.h"

#include "esp_eth_mac.h"
#include "esp_eth_phy.h"

#include "mqtt.h"
#include "webserver.h"
#include "uarts.h"
#include "esp_littlefs.h"
#include "utils/fs.h"
#include "utils/common.h"
#include "config.h"

#include "eth.h"
#include "wifi.h"

// #include "utils/nvs.h"
// #include "utils/utils.h"
#include "config.h"

#include "const/hw.h"

extern EthConfig ethConfigs[ETH_CFG_CNT];

const char *TAG = "main";

// extern BrdConfigStruct brdConfigs[BOARD_CFG_CNT];
ThisConfigStruct hwConfig;

SysVarsStruct vars;
SystemConfigStruct systemCfg;
NetworkConfigStruct networkCfg;
VpnConfigStruct vpnCfg;
MqttConfigStruct mqttCfg;

void app_main(void)
{
    initNVS();

    esp_log_level_set("*", ESP_LOG_INFO);
    // esp_log_level_set("*", ESP_LOG_INFO);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    // print_configurations();

    /* Initialize file storage */
    const char *base_path = "/fs_data";
    ESP_ERROR_CHECK(mount_storage(base_path));

    // test nvs read, seriallise and write

    // testNVSwrite();

    // start task cpu_temp

    init_temp_sensor();

    // Пример вызова функций для чтения температуры
    float temperature1 = readTemp1(true);
    float temperature2 = readTemp2(true);
    ESP_LOGI("Temperature", "Results: ~ %.1f °C -- ~ %.1f °C", temperature1, temperature2);

    printNVSFreeSpace();

    loadHwConfig(&hwConfig);
    ESP_LOGI(TAG, "Loaded board name: %s", hwConfig.board);
    loadNetworkConfig(&networkCfg);
    loadSystemConfig(&systemCfg);
    loadMqttConfig(&mqttCfg);
    loadVpnConfig(&vpnCfg);

    vTaskDelay(pdMS_TO_TICKS(1000));

    printNVSFreeSpace();

    // saveHwConfig(&hwConfig);
    // saveNetworkConfig(&networkCfg);
    // saveSystemConfig(&systemCfg);
    // saveMqttConfig(&mqttCfg);
    // saveVpnConfig(&vpnCfg);

    start_wifi(false);

    // extern esp_eth_handle_t eth_handle;
    // extern esp_netif_t *eth_netif;

    // check if board string include "S_"
    ESP_LOGW(TAG, "Board name: %s", hwConfig.board);

    if (strstr(hwConfig.board, "S_") != NULL)
    {
        ESP_LOGI(TAG, "Board is S_");
        // read value from S_ to end of string and convert to int
        char *endptr;
        int boardIndex = strtol(hwConfig.board + 2, &endptr, 10);
        if (*endptr != '\0')
        {
            ESP_LOGE(TAG, "Invalid board index: %s", hwConfig.board + 2);
            return;
        }
        ESP_LOGI(TAG, "Board index: %d", boardIndex);

        if (boardIndex < 0 || boardIndex >= BOARD_CFG_CNT)
        {
            ESP_LOGE(TAG, "Invalid board index: %d", boardIndex);
            return;
        }

        if (!start_ethernet(ethConfigs[boardIndex + 1], true)) //, &eth_handle, &eth_netif))
        {
            ESP_LOGE(TAG, "Failed to start Ethernet with configuration %d", boardIndex + 1);
            // set board name to S_boardIndex;
            ESP_LOGI(TAG, "Before snprintf: %s", hwConfig.board);
            snprintf(hwConfig.board, sizeof(hwConfig.board), "S_%d", boardIndex + 1);
            ESP_LOGI(TAG, "After snprintf: %s", hwConfig.board);
            // snprintf(hwConfig.board, sizeof(hwConfig.board), "S_%d", boardIndex+1);
            saveHwConfig(&hwConfig);
            ESP_LOGI(TAG, "Saved board name: %s", hwConfig.board);
            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_restart();
            // return;
        }
        else
        {
            ESP_LOGI(TAG, "Ethernet started with configuration %d", boardIndex + 1);
            snprintf(hwConfig.board, sizeof(hwConfig.board), "F_%d", boardIndex + 1);
            // copy brdConfigs[boardIndex+1] to hwConfig
            hwConfig.eth = ethConfigs[boardIndex + 1];
            saveHwConfig(&hwConfig);
            ESP_LOGI(TAG, "Saved board name: %s", hwConfig.board);
            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_restart();
        }
    }
    else
    {
        if (!start_ethernet(hwConfig.eth, false)) //, &eth_handle, &eth_netif))
        {
            ESP_LOGE(TAG, "Failed to start Ethernet with saved configuration");

            // set board name to S_0;
            snprintf(hwConfig.board, sizeof(hwConfig.board), "S_%d", 0);
            saveHwConfig(&hwConfig);
            ESP_LOGI(TAG, "Saved board name: %s", hwConfig.board);

            // reboot

            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_restart();
            // make hwConfig.board = brdConfigs[0].board

            /*
            for (int i = 1; i <= ETH_CFG_CNT; i++)
            {
                ESP_LOGI(TAG, "Trying Ethernet configuration %d", i);
                if (start_ethernet(ethConfigs[i], true, &eth_handle, &eth_netif))
                {
                    ESP_LOGI(TAG, "Ethernet started with configuration %d", i);
                    break;
                }
            }
            */
        }
    }
}