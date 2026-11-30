#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_mac.h"
#include "esp_system.h"

#include "config.h"
#include "board.h"
#include "eth.h"
#include "wifi.h"
#include "mqtt.h"
#include "wg.h"
#include "webserver.h"
#include "net_mdns.h"
#include "mtbridge.h"
#include "temp1w.h"
#include "per.h"
#include "chip.h"
#include "uarts.h"
#include "radio_info.h"
#include "timesync.h"
#include "netlog.h"
#include "utils/fs.h"
#include "utils/common.h"

static const char *TAG = "main";

ThisConfigStruct hwConfig;
SysVarsStruct vars;
SystemConfigStruct systemCfg;
NetworkConfigStruct networkCfg;
VpnConfigStruct vpnCfg;
MqttConfigStruct mqttCfg;
LogConfigStruct logCfg;

// systemCfg.deviceId is THE device name (mDNS, DHCP, AP SSID, MQTT, HA ...). Empty = first boot: XZG-XXXX from the
// last two bytes of the Ethernet MAC (kept in RAM; NVS stays empty until the user saves a name).
// Older firmware stored the name as "hostname" in network-config: take it over once.
static void make_device_id(void)
{
    if (systemCfg.deviceId[0] == '\0')
    {
        cJSON *legacy = loadJsonFromNvs(networkConfigKey);
        const cJSON *h = legacy ? cJSON_GetObjectItem(legacy, hostnameKey) : NULL;
        if (cJSON_IsString(h) && h->valuestring[0])
        {
            strlcpy(systemCfg.deviceId, h->valuestring, sizeof(systemCfg.deviceId));
            saveSystemConfig(&systemCfg);
        }
        cJSON_Delete(legacy);
    }
    if (systemCfg.deviceId[0] == '\0')
    {
        uint8_t mac[6] = {0};
        esp_read_mac(mac, ESP_MAC_ETH);
        snprintf(systemCfg.deviceId, sizeof(systemCfg.deviceId), "XZG-%02X%02X", mac[4], mac[5]);
    }
}

static void hardware_init(void)
{
    loadHwConfig(&hwConfig);
    if (hwConfig.status == HW_UNKNOWN)
    {
        ESP_LOGW(TAG, "No hardware config, running board autodetect");
        board_detect(&hwConfig);
        saveHwConfig(&hwConfig);
    }
    ESP_LOGW(TAG, "Board: %s (%s), status %d", hwConfig.board, hwConfig.vendor, hwConfig.status);
}

// UART mux between the ESP and the USB bridge chip (boards with uartSel pin)
static void uart_select(void)
{
    const MistConfig *m = &hwConfig.mist;
    if (m->uartSelPin == GPIO_NUM_NC)
    {
        return;
    }
    gpio_reset_pin(m->uartSelPin);
    gpio_set_direction(m->uartSelPin, GPIO_MODE_OUTPUT);
    gpio_set_level(m->uartSelPin, systemCfg.workMode ? m->uartSelPlr : !m->uartSelPlr);
}

void app_main(void)
{
    initNVS();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(mount_storage("/fs_data"));

    chip_init();
    printNVSFreeSpace();

    loadNetworkConfig(&networkCfg);
    loadSystemConfig(&systemCfg);
    loadMqttConfig(&mqttCfg);
    loadVpnConfig(&vpnCfg);
    loadLogConfig(&logCfg);
    make_device_id();
    netlog_init(); // log level + hook; sinks wait for the network themselves

    hardware_init();
    uart_select();
    per_start(&hwConfig.mist);

    if (networkCfg.ethEnable && hwConfig.eth.phyType != ETH_PHY_NONE)
    {
        if (!eth_start(&hwConfig.eth))
        {
            ESP_LOGE(TAG, "Ethernet start failed with the saved config");
        }
    }

    start_wifi();
    wifi_schedule_ap_fallback();

    webserver_start();
    net_mdns_start();
    temp1w_start(hwConfig.mist.oneWirePin);
    timesync_start();
    uarts_start(&hwConfig, systemCfg.workMode);
    radio_info_start(&hwConfig); // boot identity fill (background, gated like any probe)
    mtbridge_start(); // XZG-MT bridge emulation API on :8765
    mqtt_start(); // no-op unless mqttCfg.enable; own reconnect/backoff
    wg_start();   // no-op unless vpnCfg.wgEnable; waits for IP + SNTP in its own task

    ESP_LOGW(TAG, "%s started", systemCfg.deviceId);
}
