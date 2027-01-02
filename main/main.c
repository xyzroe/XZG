#include "i18n_dl.h"
#include "access.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "cJSON.h"
#include "driver/gpio.h"
#if CONFIG_SPIRAM
#include "esp_psram.h"
#endif

#include "config.h"
#include "net6.h"
#include "board.h"
#include "eth.h"
#include "wifi.h"
#include "mqtt.h"
#include "wg.h"
#include "webserver.h"
#include "fwupdate.h"
#include "bootgate.h"
#include "ldr_handoff.h"
#include "tls_roots.h"
#include "net_mdns.h"
#include "ble_glue.h"
#if CONFIG_XZG_ZIGBEE
#include "zigbee_glue.h"
#endif
#include "heapdiag.h"
#include "temp1w.h"
#include "ir_glue.h"
#include "per.h"
#include "chip.h"
#include "uarts.h"
#include "radio_info.h"
#include "timesync.h"
#include "netlog.h"
#include "utils/fs.h"
#include "utils/common.h"
#include "xzg_cores.h"
#include "automation_glue.h"

XZG_CORES_RECORD(CONFIG_FREERTOS_NUMBER_OF_CORES);

static const char *TAG = "main";

ThisConfigStruct hwConfig;
SysVarsStruct vars;
SystemConfigStruct systemCfg;
NetworkConfigStruct networkCfg;
VpnConfigStruct vpnCfg;
MqttConfigStruct mqttCfg;
LogConfigStruct logCfg;

// systemCfg.deviceId is THE device name (mDNS, DHCP, AP SSID, MQTT, HA ...).
// Empty = first boot: XZG-XXXX from the last two bytes of the Ethernet MAC (kept in RAM, NVS stays empty).
static void make_device_id(void)
{
    if (systemCfg.deviceId[0] == '\0')
    {
        uint8_t mac[6] = {0};
        esp_read_mac(mac, ESP_MAC_ETH);
        snprintf(systemCfg.deviceId, sizeof(systemCfg.deviceId), "XZG-%02X%02X", mac[4], mac[5]);
    }
}

static void hardware_init(void)
{
    if (hwConfig.status == HW_UNKNOWN)
    {
        ESP_LOGW(TAG, "No hardware config, running board autodetect");
        board_detect(&hwConfig);
        saveHwConfig(&hwConfig);
    }
    ESP_LOGW(TAG, "Board: %s (%s), status %d", hwConfig.board, hwConfig.vendor, hwConfig.status);
}

// UART mux between the ESP and the USB bridge chip (boards with uartSel pin). The USB mode is a software bridge through
// the ESP, so the radio always stays on the ESP side; the pin is driven instead of left floating (no known pull-down)
static void uart_select(void)
{
    const MistConfig *m = &hwConfig.mist;
    if (m->uartSelPin == GPIO_NUM_NC)
    {
        return;
    }
    gpio_reset_pin(m->uartSelPin);
    gpio_set_direction(m->uartSelPin, GPIO_MODE_OUTPUT);
    gpio_set_level(m->uartSelPin, !m->uartSelPlr);
}

// CONFIG_SPIRAM probes PSRAM on GPIO16 (CS) / GPIO17 (CLK) of ESP32-D0WD; when nothing answers
// (SPIRAM_IGNORE_NOTFOUND) both pins stay routed to the SPI signals. Boards use them for the ETH clock, PHY power or
// radio RST/UART, so hand them back as plain GPIOs.
static void psram_release_pins(void)
{
#if CONFIG_SPIRAM && CONFIG_IDF_TARGET_ESP32
    if (!esp_psram_is_initialized())
    {
        gpio_reset_pin(GPIO_NUM_16);
        gpio_reset_pin(GPIO_NUM_17);
    }
    else
    {
        ESP_LOGI("main", "PSRAM %u KB, internal free %u KB", (unsigned)(esp_psram_get_size() / 1024),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    }
#endif
}

// JSON trees (API answers, Zigbee device state and descriptions, discovery) are many small blocks: malloc() would keep
// them all internal (SPIRAM_MALLOC_ALWAYSINTERNAL). PSRAM first, internal RAM on boards without it. Plain free() fits both.
static void *json_malloc(size_t n)
{
    return heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void app_main(void)
{
    cJSON_InitHooks(&(cJSON_Hooks){.malloc_fn = json_malloc, .free_fn = free}); // before any other cJSON use
    psram_release_pins();
    chip_psram_pin(-1); // which pins the PSRAM uses, before other drivers reserve pins
    heapdiag_step("start");
    initNVS();
    ldr_crash_guard(); // an app that keeps crashing goes to the loader
    tls_roots_init(); // https roots from the certs partition, before the heap fragments (no roots in the image)
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    net6_init();
    ESP_ERROR_CHECK(mount_storage("/fs_data"));
    mount_persist(); // never fatal and never formats a used partition: state in /api root (persistState)
    heapdiag_step("fs");

    chip_init();
    printNVSFreeSpace();

    settings_load_all();
    heapdiag_step("config");
    make_device_id(); // before BLE: the ESPHome node name comes from it
    // BLE off: give the BT DRAM back now. Proxy/parser start after the boot TLS work (bootgate.c, #327): the
    // controller's reserved DRAM is not part of the heap until released, so a later start loses nothing
    if (!ble_glue_needs_stack())
        ble_glue_start();
    heapdiag_step("ble");
    netlog_init(); // log level + hook; sinks wait for the network themselves
    heapdiag_step("netlog");

    hardware_init();
    uart_select();
    per_start(&hwConfig.mist);
    heapdiag_step("hw");

    if (networkCfg.ethEnable && hwConfig.eth.phyType != ETH_PHY_NONE)
    {
        if (!eth_start(&hwConfig.eth))
        {
            ESP_LOGE(TAG, "Ethernet start failed with the saved config");
        }
    }

    heapdiag_step("eth");
    start_wifi();
    wifi_schedule_ap_fallback();

    heapdiag_step("wifi");
#if CONFIG_XZG_IR
    ir_glue_start(); // pins of the hardware profile, presets in /persist/ir; before its web API can be called
    heapdiag_step("ir");
#endif
    webserver_start();
    heapdiag_step("httpd");
    ldr_handoff_init(); // loader result (if any) -> log + /api/loader/status
    ldr_set_mirror(systemCfg.ghMirror); // the loader downloads through the same GitHub mirror
    fwu_init(); // release check, forced FS update, app rollback confirmation
    i18n_start(); // the chosen web UI language: downloaded in the background when missing (docs/I18N.md)
    net_mdns_start();
    heapdiag_step("mdns");
    temp1w_start(hwConfig.mist.oneWirePin);
    timesync_start();
    heapdiag_step("time");
    uarts_start(&hwConfig);
    heapdiag_step("uarts");
    radio_info_start(&hwConfig); // boot identity fill (background, gated like any probe)
    heapdiag_step("radioinfo");
    mqtt_start(); // no-op unless mqttCfg.enable; own reconnect/backoff
    heapdiag_step("mqtt");
    au_glue_start(); // automations: crash/safe-mode check now, engine task 60 s after boot (when switched on)
    wg_start();   // no-op unless vpnCfg.wgEnable; waits for IP + SNTP in its own task
    bootgate_start(); // BLE proxy/parser + Zigbee coordinator: after the boot TLS work, hard deadline
    heapdiag_step("end");

    ESP_LOGW(TAG, "%s started", systemCfg.deviceId);
}
