/*
 * ESPHome Bluetooth proxy for ESP-IDF (NimBLE).
 *
 * Turns an ESP32 into a Bluetooth proxy that Home Assistant talks to over the ESPHome native API
 * (TCP :6053, optional Noise encryption): raw advertisement forwarding with filtering/batching and
 * active GATT connections (read/write/notify/pair/unpair/clear-cache).
 *
 * The component has no UI, storage or network-stack policy of its own: the application provides
 * a configuration struct (from NVS, Kconfig, a web page, ...) and calls esphome_bt_proxy_start()
 * once the network stack is up.
 */
#ifndef ESPHOME_BT_PROXY_H
#define ESPHOME_BT_PROXY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Version of the ESPHome native API this component implements (Home Assistant compares it to its minimum). */
#define ESPHOME_BT_PROXY_API_VERSION "2026.5.1"

/* ESPHome BluetoothProxyFeature flags that are advertised to Home Assistant by default. */
#define ESPHOME_BT_PROXY_DEFAULT_FEATURES 0x7Fu

typedef struct {
    /* --- identity (all optional; NULL -> default) -------------------------------------------- */
    const char *node_name;        /* ESPHome node/mDNS name; sanitised to [a-z0-9-], default "esphome-ble-proxy" */
    const char *friendly_name;    /* human-readable name shown in Home Assistant; NULL -> node_name */
    const char *server_info;      /* default "ESPHome BLE proxy" */
    const char *project_name;     /* e.g. "vendor.product", default "" */
    const char *project_version;  /* default "" */
    const char *model;            /* default "ESP32" */
    const char *manufacturer;     /* default "Espressif" */
    const char *network;          /* mDNS TXT "network": "ethernet" or "wifi", default "wifi" */
    const uint8_t *mac;           /* 6 bytes shown as the device MAC; NULL -> factory MAC (ESP_MAC_WIFI_STA) */

    /* --- API server --------------------------------------------------------------------------- */
    uint16_t port;                /* 0 -> 6053 */
    uint8_t max_clients;          /* simultaneous Home Assistant connections, 0 -> 2 (cap: Kconfig) */
    uint8_t max_connections;      /* simultaneous GATT connections, 0 -> 2, cap 3 */
    /* Optional connection filter (IP allow/deny lists, ...): called with each accepted TCP socket,
     * return false to drop it. Runs in the API task; must not block. */
    bool (*accept_cb)(int fd, void *ctx);
    void *accept_ctx;
    const char *noise_psk_b64;    /* base64 of a 32-byte key (ESPHome "encryption: key"); NULL/"" -> plaintext */

    /* --- scanner ------------------------------------------------------------------------------ */
    bool active_scan;             /* active scan (requests scan responses) */
    uint16_t scan_interval_ms;    /* 0 -> 100 */
    uint16_t scan_window_ms;      /* 0 -> 50 (clamped to the interval) */

    /* --- filter ------------------------------------------------------------------------------- */
    int8_t rssi_min;              /* drop adverts weaker than this (dBm, e.g. -95); 0 = disabled */
    uint16_t dedupe_ms;           /* suppress repeats of the same advert for this long, 0 = off */
    uint16_t rate_max;            /* max forwarded adverts per second, 0 = unlimited */
    uint16_t batch_ms;            /* batching window, 0 -> 100 */
    const char *allow;            /* comma/space separated MAC allow list ("AA:BB:..."), NULL/"" = all */
    const char *deny;             /* comma/space separated MAC deny list */
} esphome_bt_proxy_config_t;

/* All-zero configuration: every field means "use the default". */
#define ESPHOME_BT_PROXY_CONFIG_DEFAULT() { 0 }

typedef struct {
    bool scanning;
    uint32_t adv_rate;            /* forwarded adverts per second (last window) */
    uint32_t adv_seen, adv_dropped;
    uint8_t clients;              /* connected Home Assistant API clients */
    uint8_t conn_used, conn_max;  /* GATT connections */
    uint32_t heap_free, heap_min, heap_largest;
} esphome_bt_proxy_status_t;

typedef struct {
    uint8_t mac[6];
    int8_t rssi;
    uint32_t age_ms;
} esphome_bt_proxy_device_t;

/* Starts the NimBLE host, the scanner and the API server task (which waits for the network by retrying).
 * Call once, after the network stack (netif/lwIP) is initialised. Copies the configuration. */
esp_err_t esphome_bt_proxy_start(const esphome_bt_proxy_config_t *cfg);
bool esphome_bt_proxy_is_running(void);

/* Registers "_esphomelib._tcp" in mDNS so Home Assistant discovers the proxy. Call after mdns_init()
 * and after esphome_bt_proxy_start(). Safe to call when the proxy is not running (no-op). */
esp_err_t esphome_bt_proxy_mdns_register(void);

/* Permanently gives the Bluetooth controller DRAM back to the heap (~100 KB on ESP32). Only valid when
 * the proxy has NOT been started since boot; Bluetooth cannot be used again until the next reboot.
 * Call early in app_main() when the feature is disabled. */
esp_err_t esphome_bt_proxy_release_memory(void);

void esphome_bt_proxy_get_status(esphome_bt_proxy_status_t *out);
/* Most recently seen devices (newest first); returns how many entries were written (<= max). */
size_t esphome_bt_proxy_get_devices(esphome_bt_proxy_device_t *out, size_t max);

#ifdef __cplusplus
}
#endif
#endif
