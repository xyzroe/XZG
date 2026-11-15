#include "wifi.h"
#include "utils/network.h"

extern SysVarsStruct vars;
extern NetworkConfigStruct networkCfg;

static esp_netif_t *iface = NULL;

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    if (event_id == WIFI_EVENT_STA_START)
    {
        ESP_LOGI(LOG_TAG(), "Wi-Fi Station Started");
        esp_wifi_connect();
    }
    else if (event_id == WIFI_EVENT_STA_DISCONNECTED)
    {
        ESP_LOGI(LOG_TAG(), "Wi-Fi Disconnected");
        vars.connectedWifi = false;
        esp_wifi_connect();
    }
}

static void ip_event_handler(void *arg, esp_event_base_t event_base,
                             int32_t event_id, void *event_data)
{
    if (event_id == IP_EVENT_STA_GOT_IP)
    {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        char ip_str[IP4ADDR_STRLEN_MAX];
        esp_ip4_addr_t *ip4 = &event->ip_info.ip;

        ESP_LOGI(LOG_TAG(), "Got IP Address: %s", esp_ip4addr_ntoa(ip4, ip_str, sizeof(ip_str)));

        vars.connectedWifi = true;

        print_routing_table();

        // webserver_start();

        // mqtt_start();

        // uarts_start();
    }
}

bool start_wifi(bool with_restart)
{
    if (!networkCfg.wifiEnable)
    {
        ESP_LOGW(LOG_TAG(), "Wi-Fi is disabled in configuration");
        return false;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &ip_event_handler, NULL));

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = "",
            .password = "",
            .threshold.authmode = WIFI_AUTH_WPA_WPA2_PSK,
        },
    };

    strncpy((char *)wifi_config.sta.ssid, networkCfg.wifiSsid, sizeof(wifi_config.sta.ssid) - 1);
    strncpy((char *)wifi_config.sta.password, networkCfg.wifiPass, sizeof(wifi_config.sta.password) - 1);

    iface = esp_netif_create_default_wifi_sta();
    /*
    if (!networkCfg.wifiDhcp)
    {
        esp_netif_t *netif = esp_netif_create_default_wifi_sta();
        esp_netif_dhcpc_stop(netif);

        esp_netif_ip_info_t ip_info;
        ip4addr_aton(networkCfg.wifiIp, &ip_info.ip);
        ip4addr_aton(networkCfg.wifiMask, &ip_info.netmask);
        ip4addr_aton(networkCfg.wifiGate, &ip_info.gw);

        ESP_ERROR_CHECK(esp_netif_set_ip_info(netif, &ip_info));

        esp_netif_dns_info_t dns1, dns2;
        ip4addr_aton(networkCfg.wifiDns1, &dns1.ip.u_addr.ip4);
        ip4addr_aton(networkCfg.wifiDns2, &dns2.ip.u_addr.ip4);

        ESP_ERROR_CHECK(esp_netif_set_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns1));
        ESP_ERROR_CHECK(esp_netif_set_dns_info(netif, ESP_NETIF_DNS_BACKUP, &dns2));
    }
    */

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    if (with_restart)
    {
        ESP_ERROR_CHECK(esp_wifi_stop());
        ESP_ERROR_CHECK(esp_wifi_start());
        ESP_LOGI(__func__, "Wi-Fi connection tested successfully");
    }
    else
    {
        ESP_LOGI(__func__, "Wi-Fi connection started successfully");
    }
    // ESP_ERROR_CHECK(esp_netif_set_default_wifi(NULL));

    strncpy(vars.wifiMac, getWifiMacAddress(), sizeof(vars.wifiMac) - 1);
    vars.wifiMac[sizeof(vars.wifiMac) - 1] = '\0';

    return true;
}

// Функция для получения MAC-адреса Wi-Fi
const char *getWifiMacAddress()
{
    static char mac_str[18];
    uint8_t mac[6];
    esp_wifi_get_mac(ESP_IF_WIFI_STA, mac);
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