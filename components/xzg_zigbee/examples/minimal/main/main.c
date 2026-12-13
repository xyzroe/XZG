// Minimal xzg_zigbee host: a Z-Stack or EZSP radio on UART1, no MQTT, no web server.
// The device database and library cache are stored under fs_root: mount a filesystem (LittleFS, FAT, ...) there
// before the call, the example only names the path.
#include "esp_log.h"
#include "nvs_flash.h"
#include "xzg_zigbee.h"

static const char *TAG = "example";

void app_main(void)
{
    ESP_ERROR_CHECK(nvs_flash_init());

    xzg_zigbee_config_t cfg = {
        .adapter = ZB_ADP_ZSTACK, // or ZB_ADP_EZSP
        .transport = {.url = "uart", .baud = 115200, .uart_num = 1, .tx_pin = 17, .rx_pin = 18},
        .channel = 11,
        .lib_url = NULL, // device library base URL; NULL = no library, devices get the generic description
        .max_devices = 64,
        .fs_root = "/zigbee",
    };
    ESP_LOGI(TAG, "start: %s", esp_err_to_name(xzg_zigbee_start(&cfg)));
}
