/* Minimal ESPHome BLE proxy over Wi-Fi. Set the credentials with `idf.py menuconfig` -> Example. */
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "mdns.h"
#include "nvs_flash.h"
#include "esphome_ble_proxy.h"

#define WIFI_SSID CONFIG_EXAMPLE_WIFI_SSID
#define WIFI_PASS CONFIG_EXAMPLE_WIFI_PASSWORD

void app_main(void)
{
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t wc = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wc));
    wifi_config_t w = { .sta = { .ssid = WIFI_SSID, .password = WIFI_PASS } };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &w));
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_connect();

    ESP_ERROR_CHECK(mdns_init());

    esphome_ble_proxy_config_t cfg = ESPHOME_BLE_PROXY_CONFIG_DEFAULT();
    cfg.node_name = "ble-proxy";
    cfg.rssi_min = -95;
    cfg.dedupe_ms = 1000;
    ESP_ERROR_CHECK(esphome_ble_proxy_start(&cfg)); // the API task retries until the network is up
    esphome_ble_proxy_mdns_register();
}
