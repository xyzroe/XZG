#include "wifi.h"
#include "utils/network.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "captive.h"

extern SysVarsStruct vars;
extern NetworkConfigStruct networkCfg;
extern SystemConfigStruct systemCfg;

#define AP_FALLBACK_DELAY_MS 60000 // STA gets a full minute before the fallback AP comes up

static esp_netif_t *sta_netif = NULL;
static esp_netif_t *ap_netif = NULL;
static bool wifi_started = false;
static bool ap_bridged = false;
static bool sta_enabled = false;
static bool scan_running = false;
static esp_timer_handle_t ap_timer = NULL;

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    switch (event_id)
    {
    case WIFI_EVENT_STA_START:
        if (sta_enabled)
        {
            esp_wifi_connect();
        }
        break;
    case WIFI_EVENT_STA_CONNECTED:
        esp_netif_create_ip6_linklocal(sta_netif);
        break;
    case WIFI_EVENT_STA_DISCONNECTED:
        vars.connectedWifi = false;
        if (sta_enabled && !scan_running)
        {
            esp_wifi_connect();
        }
        wifi_schedule_ap_fallback(); // STA lost while Ethernet is down too: fallback AP after the grace period
        break;
    case WIFI_EVENT_SCAN_DONE:
        scan_running = false;
        if (sta_enabled && !vars.connectedWifi)
        {
            esp_wifi_connect();
        }
        break;
    case WIFI_EVENT_AP_STACONNECTED:
        ESP_LOGI(__func__, "AP client connected");
        break;
    default:
        break;
    }
}

static void ip_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    if (event_id == IP_EVENT_STA_GOT_IP)
    {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(__func__, "IP " IPSTR, IP2STR(&event->ip_info.ip));
        vars.connectedWifi = true;
        print_routing_table();
    }
}

static void wifi_apply_static_ip(void)
{
    if (networkCfg.wifiDhcp)
    {
        return;
    }
    esp_netif_dhcpc_stop(sta_netif);
    esp_netif_ip_info_t ip = {0};
    ip.ip.addr = networkCfg.wifiIp.addr;
    ip.netmask.addr = networkCfg.wifiMask.addr;
    ip.gw.addr = networkCfg.wifiGate.addr;
    esp_netif_set_ip_info(sta_netif, &ip);
    esp_netif_dns_info_t dns = {0};
    dns.ip.type = ESP_IPADDR_TYPE_V4;
    dns.ip.u_addr.ip4.addr = networkCfg.wifiDns1.addr;
    esp_netif_set_dns_info(sta_netif, ESP_NETIF_DNS_MAIN, &dns);
    dns.ip.u_addr.ip4.addr = networkCfg.wifiDns2.addr;
    esp_netif_set_dns_info(sta_netif, ESP_NETIF_DNS_BACKUP, &dns);
}

// Wi-Fi driver is always initialised so scanning and AP fallback work on ETH-only setups.
static void wifi_init_once(void)
{
    if (sta_netif)
    {
        return;
    }
    sta_netif = esp_netif_create_default_wifi_sta();
    esp_netif_set_route_prio(sta_netif, 20); // below Ethernet, above the fallback AP
    if (systemCfg.deviceId[0])
    {
        esp_netif_set_hostname(sta_netif, systemCfg.deviceId);
    }
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &ip_event_handler, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
}

static void wifi_ensure_started(void)
{
    if (!wifi_started)
    {
        ESP_ERROR_CHECK(esp_wifi_start());
        wifi_started = true;
    }
}

bool start_wifi(void)
{
    strlcpy(vars.wifiMac, getWifiMacAddress(), sizeof(vars.wifiMac));

    sta_enabled = networkCfg.wifiEnable && networkCfg.wifiSsid[0];
    // bridged mode only works when the Ethernet side really came up; otherwise use a standalone AP
    bool ap_always = networkCfg.apMode == AP_MODE_ALWAYS || networkCfg.apMode == AP_MODE_BRIDGE;
    if (!sta_enabled)
    {
        if (ap_always)
        {
            wifi_start_ap();
        }
        // driver (~36 KB heap) is initialised lazily by the AP fallback or a scan request
        ESP_LOGI(__func__, "STA disabled");
        return false;
    }
    wifi_init_once();

    wifi_config_t wifi_config = {0};
    strlcpy((char *)wifi_config.sta.ssid, networkCfg.wifiSsid, sizeof(wifi_config.sta.ssid));
    strlcpy((char *)wifi_config.sta.password, networkCfg.wifiPass, sizeof(wifi_config.sta.password));
    wifi_config.sta.threshold.authmode = networkCfg.wifiPass[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    wifi_apply_static_ip();
    if (ap_always)
    {
        // AP+STA mode has to be set before the driver starts: a mode switch later stops the AP port
        // and with it the Ethernet bridge
        wifi_start_ap();
    }
    wifi_ensure_started();
    ESP_LOGI(__func__, "STA connecting to '%s'", networkCfg.wifiSsid);
    return true;
}

esp_err_t wifi_bridge_add_ap_port(esp_netif_br_glue_handle_t glue)
{
    wifi_init_once();
    esp_netif_inherent_config_t cfg = ESP_NETIF_INHERENT_DEFAULT_WIFI_AP();
    cfg.flags = ESP_NETIF_FLAG_AUTOUP; // bridged ports carry no other flags
    cfg.ip_info = NULL;                // the bridge owns the IP
    ap_netif = esp_netif_create_wifi(WIFI_IF_AP, &cfg);
    if (!ap_netif)
    {
        return ESP_FAIL;
    }
    esp_err_t err = esp_wifi_set_default_wifi_ap_handlers();
    if (err == ESP_OK)
    {
        err = esp_netif_br_glue_add_wifi_port(glue, ap_netif);
    }
    if (err == ESP_OK)
    {
        ap_bridged = true;
    }
    return err;
}

void wifi_start_ap(void)
{
    if (vars.apStarted)
    {
        return;
    }
    wifi_init_once();
    if (!ap_netif)
    {
        ap_netif = esp_netif_create_default_wifi_ap();
    }
    wifi_config_t ap = {0};
    strlcpy((char *)ap.ap.ssid, networkCfg.apSsid[0] ? networkCfg.apSsid : (systemCfg.deviceId[0] ? systemCfg.deviceId : "XZG"), sizeof(ap.ap.ssid));
    ap.ap.ssid_len = strlen((char *)ap.ap.ssid);
    ap.ap.channel = networkCfg.apChannel >= 1 && networkCfg.apChannel <= 13 ? networkCfg.apChannel : 1;
    ap.ap.max_connection = 4;
    if (strlen(networkCfg.apPass) >= 8)
    {
        strlcpy((char *)ap.ap.password, networkCfg.apPass, sizeof(ap.ap.password));
        ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    }
    else
    {
        ap.ap.authmode = WIFI_AUTH_OPEN;
    }
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    wifi_ensure_started();
    vars.apStarted = true;
    if (!ap_bridged)
    {
        // captive portal: DHCP option 114 + DNS for every name -> the OS offers to open the web UI
        static const char portal_url[] = "http://192.168.4.1/";
        esp_netif_dhcps_stop(ap_netif);
        esp_netif_dhcps_option(ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_CAPTIVEPORTAL_URI, (void *)portal_url, sizeof(portal_url) - 1);
        uint8_t offer_dns = 1;
        esp_netif_dhcps_option(ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offer_dns, sizeof(offer_dns));
        esp_netif_dns_info_t dns = {0};
        dns.ip.type = ESP_IPADDR_TYPE_V4;
        esp_netif_str_to_ip4("192.168.4.1", &dns.ip.u_addr.ip4);
        esp_netif_set_dns_info(ap_netif, ESP_NETIF_DNS_MAIN, &dns);
        esp_netif_dhcps_start(ap_netif);
        captive_dns_start();
    }
    if (ap_bridged)
    {
        ESP_LOGW(__func__, "AP '%s' up, bridged to ETH", (char *)ap.ap.ssid);
    }
    else
    {
        ESP_LOGW(__func__, "AP '%s' up, 192.168.4.1", (char *)ap.ap.ssid);
    }
}

static void ap_fallback_task(void *arg)
{
    wifi_start_ap(); // may run esp_wifi_init(): keep it off the small esp_timer stack
    vTaskDelete(NULL);
}

static void ap_fallback_cb(void *arg)
{
    if (!vars.connectedEther && !vars.connectedWifi)
    {
        ESP_LOGW(__func__, "No network after %d s", AP_FALLBACK_DELAY_MS / 1000);
        if (xTaskCreate(ap_fallback_task, "ap_fb", 4096, NULL, 5, NULL) != pdPASS)
        {
            wifi_start_ap();
        }
    }
}

void wifi_schedule_ap_fallback(void)
{
    const esp_timer_create_args_t args = {.callback = ap_fallback_cb, .name = "ap_fallback"};
    if (!ap_timer && esp_timer_create(&args, &ap_timer) != ESP_OK)
    {
        return;
    }
    // called at boot and on every link loss at runtime; one pending timer is enough
    if (vars.apStarted || esp_timer_is_active(ap_timer))
    {
        return;
    }
    esp_timer_start_once(ap_timer, (uint64_t)AP_FALLBACK_DELAY_MS * 1000);
}

esp_err_t wifi_scan_start(void)
{
    wifi_init_once();
    wifi_ensure_started();
    if (scan_running)
    {
        return ESP_OK;
    }
    if (sta_enabled && !vars.connectedWifi)
    {
        esp_wifi_disconnect(); // a pending connect blocks the scan
    }
    esp_err_t err = esp_wifi_scan_start(NULL, false);
    scan_running = err == ESP_OK;
    return err;
}

// Returns NULL while a scan is running, otherwise an array of {ssid, rssi, channel, secure(authmode)}.
cJSON *wifi_scan_results(void)
{
    if (scan_running)
    {
        return NULL;
    }
    uint16_t num = 20;
    wifi_ap_record_t *recs = calloc(num, sizeof(wifi_ap_record_t));
    cJSON *arr = cJSON_CreateArray();
    if (recs && esp_wifi_scan_get_ap_records(&num, recs) == ESP_OK)
    {
        for (int i = 0; i < num; i++)
        {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "ssid", (char *)recs[i].ssid);
            cJSON_AddNumberToObject(o, "rssi", recs[i].rssi);
            cJSON_AddNumberToObject(o, "channel", recs[i].primary);
            cJSON_AddNumberToObject(o, "secure", recs[i].authmode); // wifi_auth_mode_t, decoded by the web UI
            cJSON_AddItemToArray(arr, o);
        }
    }
    free(recs);
    return arr;
}

int wifi_get_rssi(void)
{
    int rssi = 0;
    if (vars.connectedWifi && esp_wifi_sta_get_rssi(&rssi) == ESP_OK)
    {
        return rssi;
    }
    return 0;
}

// Функция для получения MAC-адреса Wi-Fi
const char *getWifiMacAddress()
{
    static char mac_str[18];
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA); // works before esp_wifi_init()
    snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return mac_str;
}

// Функция для получения IP-адреса Wi-Fi
const char *getWifiIpAddress()
{
    static char ip_str[16];
    esp_netif_ip_info_t ip_info;
    esp_netif_t *wifi_netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (wifi_netif && esp_netif_get_ip_info(wifi_netif, &ip_info) == ESP_OK)
    {
        snprintf(ip_str, sizeof(ip_str), IPSTR, IP2STR(&ip_info.ip));
    }
    else
    {
        strcpy(ip_str, "0.0.0.0");
    }
    return ip_str;
}

// Функция для получения маски подсети Wi-Fi
const char *getWifiSubnetMask()
{
    static char mask_str[16];
    esp_netif_ip_info_t ip_info;
    esp_netif_t *wifi_netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (wifi_netif && esp_netif_get_ip_info(wifi_netif, &ip_info) == ESP_OK)
    {
        snprintf(mask_str, sizeof(mask_str), IPSTR, IP2STR(&ip_info.netmask));
    }
    else
    {
        strcpy(mask_str, "0.0.0.0");
    }
    return mask_str;
}

// Функция для получения шлюза Wi-Fi
const char *getWifiGateway()
{
    static char gw_str[16];
    esp_netif_ip_info_t ip_info;
    esp_netif_t *wifi_netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (wifi_netif && esp_netif_get_ip_info(wifi_netif, &ip_info) == ESP_OK)
    {
        snprintf(gw_str, sizeof(gw_str), IPSTR, IP2STR(&ip_info.gw));
    }
    else
    {
        strcpy(gw_str, "0.0.0.0");
    }
    return gw_str;
}

// Функция для получения основного DNS-адреса Wi-Fi
const char *getWifiDns1()
{
    static char dns_str[16];
    esp_netif_dns_info_t dns_info;
    esp_netif_t *wifi_netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (wifi_netif && esp_netif_get_dns_info(wifi_netif, ESP_NETIF_DNS_MAIN, &dns_info) == ESP_OK)
    {
        snprintf(dns_str, sizeof(dns_str), IPSTR, IP2STR(&dns_info.ip.u_addr.ip4));
    }
    else
    {
        strcpy(dns_str, "0.0.0.0");
    }
    return dns_str;
}

// Функция для получения резервного DNS-адреса Wi-Fi
const char *getWifiDns2()
{
    static char dns_str[16];
    esp_netif_dns_info_t dns_info;
    esp_netif_t *wifi_netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (wifi_netif && esp_netif_get_dns_info(wifi_netif, ESP_NETIF_DNS_BACKUP, &dns_info) == ESP_OK)
    {
        snprintf(dns_str, sizeof(dns_str), IPSTR, IP2STR(&dns_info.ip.u_addr.ip4));
    }
    else
    {
        strcpy(dns_str, "0.0.0.0");
    }
    return dns_str;
}

// Функция для получения IPv6-адреса Wi-Fi
const char *getWifiIPv6Address()
{
    static char ipv6_str[40];
    esp_ip6_addr_t ipv6;
    esp_netif_t *wifi_netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (wifi_netif && esp_netif_get_ip6_linklocal(wifi_netif, &ipv6) == ESP_OK)
    {
        snprintf(ipv6_str, sizeof(ipv6_str), IPV6STR, IPV62STR(ipv6));
    }
    else
    {
        strcpy(ipv6_str, "::");
    }
    return ipv6_str;
}
bool wifi_ap_status(char *ssid, size_t ssid_len, uint8_t *channel, int *clients, bool *secured, bool *bridged)
{
    if (!vars.apStarted)
    {
        return false;
    }
    wifi_config_t cfg;
    if (esp_wifi_get_config(WIFI_IF_AP, &cfg) != ESP_OK)
    {
        return false;
    }
    strlcpy(ssid, (const char *)cfg.ap.ssid, ssid_len);
    *channel = cfg.ap.channel;
    *secured = cfg.ap.authmode != WIFI_AUTH_OPEN;
    *bridged = ap_bridged;
    wifi_sta_list_t list = {0};
    *clients = esp_wifi_ap_get_sta_list(&list) == ESP_OK ? list.num : 0;
    return true;
}
