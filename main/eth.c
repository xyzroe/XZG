
#include "eth.h"
#include "utils/network.h"

extern SysVarsStruct vars;

esp_eth_handle_t eth_handle = NULL;
// esp_netif_t *eth_netif = NULL;

static void eth_event_handler(void *arg, esp_event_base_t event_base,
                              int32_t event_id, void *event_data)
{
    ESP_LOGI(LOG_TAG(), "Ethernet Event: %li", event_id);
    esp_netif_t *eth_netif = esp_netif_get_handle_from_ifkey("ETH_DEF");
    vars.ethSpeed = getEthSpeed(eth_netif);
    if (event_id == ETHERNET_EVENT_CONNECTED)
    {
        ESP_LOGI(LOG_TAG(), "Ethernet Link Up");
        vars.connectedEther = true;
    }
    else if (event_id == ETHERNET_EVENT_DISCONNECTED)
    {
        ESP_LOGI(LOG_TAG(), "Ethernet Link Down");
        vars.connectedEther = false;
    }
}

static void got_ip_event_handler(void *arg, esp_event_base_t event_base,
                                 int32_t event_id, void *event_data)
{
    ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
    char ip_str[IP4ADDR_STRLEN_MAX];
    esp_ip4_addr_t *ip4 = &event->ip_info.ip;

    char gw_str[IP4ADDR_STRLEN_MAX];
    esp_ip4_addr_t *gw4 = &event->ip_info.gw;

    ESP_LOGI(LOG_TAG(), "Got IP Address: %s", esp_ip4addr_ntoa(ip4, ip_str, sizeof(ip_str)));
    ESP_LOGI(LOG_TAG(), "Got Gateway Address: %s", esp_ip4addr_ntoa(gw4, gw_str, sizeof(gw_str)));

    print_routing_table();

    webserver_start();

    mqtt_start();

    // uarts_start();
}

bool start_ethernet(EthConfig config, bool with_restart) //, esp_eth_handle_t *eth_handle, esp_netif_t **eth_netif)
{
    // Освобождение предыдущих ресурсов, если они существуют
    if (eth_handle != NULL)
    {
        ESP_LOGW(__func__, "Releasing previous Ethernet handle");
        esp_err_t ret = esp_eth_stop(eth_handle);
        if (ret != ESP_OK)
        {
            ESP_LOGW(__func__, "Ethernet driver not started, skipping stop: %s", esp_err_to_name(ret));
        }

        ret = esp_eth_driver_uninstall(eth_handle);
        if (ret != ESP_OK)
        {
            ESP_LOGW(__func__, "Ethernet driver not installed, skipping uninstall: %s", esp_err_to_name(ret));
        }
        else
        {
            eth_handle = NULL;
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
        ESP_LOGW(__func__, "Ethernet driver uninstalled");
    }

    esp_netif_t *eth_netif = esp_netif_get_handle_from_ifkey("ETH_DEF");
    if (eth_netif != NULL)
    {
        ESP_LOGW(__func__, "Destroying previous network interface");
        esp_netif_destroy(eth_netif);
        eth_netif = NULL;
    }

    // Настройка Ethernet MAC и PHY
    eth_esp32_emac_config_t esp32_emac_config = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    esp32_emac_config.smi_mdc_gpio_num = config.mdcPin;  // GPIO для MDC
    esp32_emac_config.smi_mdio_gpio_num = config.mdiPin; // GPIO для MDIO
    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();

    switch (config.clkMode)
    {
    case ETH_CLOCK_GPIO0_IN:
        esp32_emac_config.clock_config.rmii.clock_mode = EMAC_CLK_EXT_IN;
        esp32_emac_config.clock_config.rmii.clock_gpio = 0;
        break;
    case ETH_CLOCK_GPIO0_OUT:
        esp32_emac_config.clock_config.rmii.clock_mode = EMAC_CLK_OUT;
        esp32_emac_config.clock_config.rmii.clock_gpio = 0;
        break;
    case ETH_CLOCK_GPIO16_OUT:
        esp32_emac_config.clock_config.rmii.clock_mode = EMAC_CLK_OUT;
        esp32_emac_config.clock_config.rmii.clock_gpio = 16;
        break;
    case ETH_CLOCK_GPIO17_OUT:
        esp32_emac_config.clock_config.rmii.clock_mode = EMAC_CLK_OUT;
        esp32_emac_config.clock_config.rmii.clock_gpio = 17;
        break;
    }

    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.phy_addr = config.addr;         // Адрес PHY
    phy_config.reset_gpio_num = config.pwrPin; // GPIO для сброса PHY

    esp_netif_config_t cfg = ESP_NETIF_DEFAULT_ETH();
    eth_netif = esp_netif_new(&cfg);
    if (eth_netif == NULL)
    {
        ESP_LOGE(__func__, "Failed to create new network interface");
        return false;
    }

    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&esp32_emac_config, &mac_config);
    if (!mac)
    {
        ESP_LOGE(__func__, "Failed to initialize MAC with MDC GPIO: %d, MDIO GPIO: %d", esp32_emac_config.smi_mdc_gpio_num, esp32_emac_config.smi_mdio_gpio_num);
        // return false;
    }

    esp_eth_phy_t *phy = esp_eth_phy_new_lan87xx(&phy_config);
    if (!phy)
    {
        ESP_LOGE(__func__, "Failed to initialize PHY with address: %lu, reset GPIO: %d", phy_config.phy_addr, phy_config.reset_gpio_num);
        return false;
    }

    esp_eth_config_t full_config = ETH_DEFAULT_CONFIG(mac, phy);

    esp_err_t ret = esp_eth_driver_install(&full_config, &eth_handle);
    if (ret != ESP_OK)
    {
        // release resources
        // Отключение прерываний на пинах MDC и MDIO
        if (config.mdcPin >= 0 && config.mdcPin < GPIO_NUM_MAX)
        {
            gpio_intr_disable(config.mdcPin);
            ESP_LOGI(__func__, "Interrupts disabled for MDC GPIO%d", config.mdcPin);
        }

        if (config.mdiPin >= 0 && config.mdiPin < GPIO_NUM_MAX)
        {
            gpio_intr_disable(config.mdiPin);
            ESP_LOGI(__func__, "Interrupts disabled for MDIO GPIO%d", config.mdiPin);
        }
        esp_eth_driver_uninstall(eth_handle);
        esp_netif_destroy(eth_netif);
        eth_handle = NULL;
        eth_netif = NULL;
        ESP_LOGE(__func__, "Failed to install Ethernet driver: %s", esp_err_to_name(ret));
        return false;
    }

    ESP_ERROR_CHECK(esp_netif_attach(eth_netif, esp_eth_new_netif_glue(eth_handle)));

    ESP_ERROR_CHECK(esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, &eth_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, &got_ip_event_handler, NULL));

    ESP_ERROR_CHECK(esp_eth_start(eth_handle));

    if (with_restart)
    {

        ret = esp_eth_stop(eth_handle);
        if (ret != ESP_OK)
        {
            ESP_LOGE(__func__, "Failed to stop Ethernet driver: %s", esp_err_to_name(ret));
            return false;
        }

        ret = esp_eth_start(eth_handle);
        if (ret != ESP_OK)
        {
            ESP_LOGE(__func__, "Failed to start Ethernet driver: %s", esp_err_to_name(ret));
            return false;
        }
        ESP_LOGI(__func__, "Ethernet connection tested successfully");
    }
    else
    {
        ESP_LOGI(__func__, "Ethernet connection started successfully");
    }

    // Получаем MAC-адрес используя функцию getEthMacAddress
    const char *mac_str = getEthMacAddress(); // eth_handle);
    if (mac_str == NULL)
    {
        ESP_LOGE(__func__, "Failed to get MAC address");
        vTaskDelay(pdMS_TO_TICKS(100000));
        return false;
    }
    // Копируем MAC-адрес в глобальную переменную vars.ethMac
    strncpy(vars.ethMac, mac_str, sizeof(vars.ethMac) - 1);
    vars.ethMac[sizeof(vars.ethMac) - 1] = '\0'; // Гарантируем завершение строки

    ESP_LOGI(__func__, "MAC address saved to vars.ethMac: %s", vars.ethMac);

    return true;
}

const char *getEthMacAddress() // esp_eth_handle_t *eth_handle)
{
    ESP_LOGW(__func__, "try to get MAC address");
    // Получаем MAC-адрес
    uint8_t mac_addr[6];
    esp_err_t ret = esp_eth_ioctl(eth_handle, ETH_CMD_G_MAC_ADDR, mac_addr);
    if (ret != ESP_OK)
    {
        ESP_LOGE(__func__, "Failed to get MAC address: %s", esp_err_to_name(ret));
        return NULL;
    }
    ESP_LOGI(__func__, "MAC address: %02X:%02X:%02X:%02X:%02X:%02X",
             mac_addr[0], mac_addr[1], mac_addr[2],
             mac_addr[3], mac_addr[4], mac_addr[5]);

    // Форматируем MAC в строку (XX:XX:XX:XX:XX:XX)
    static char mac_str[18];
    snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac_addr[0], mac_addr[1], mac_addr[2],
             mac_addr[3], mac_addr[4], mac_addr[5]);

    ESP_LOGI(__func__, "Formatted MAC address: %s", mac_str);
    return mac_str;
}

// Функция для получения скорости Ethernet
uint8_t getEthSpeed()
{
    eth_speed_t speed;
    esp_netif_t *eth_netif = esp_netif_get_handle_from_ifkey("ETH_DEF");
    esp_err_t ret = esp_eth_ioctl(eth_netif, ETH_CMD_G_SPEED, &speed);
    if (ret != ESP_OK)
    {
        return 0; // Нет подключения или ошибка
    }
    return (speed == ETH_SPEED_100M) ? 100 : 10;
}

// Функция для получения IP-адреса Ethernet
const char *getEthIpAddress()
{
    static char ip_str[16];
    esp_netif_ip_info_t ip_info;
    esp_netif_t *eth_netif = esp_netif_get_handle_from_ifkey("ETH_DEF");
    if (eth_netif && esp_netif_get_ip_info(eth_netif, &ip_info) == ESP_OK)
    {
        snprintf(ip_str, sizeof(ip_str), IPSTR, IP2STR(&ip_info.ip));
    }
    else
    {
        strcpy(ip_str, "0.0.0.0");
    }
    return ip_str;
}

// Функция для получения маски подсети Ethernet
const char *getEthSubnetMask()
{
    static char mask_str[16];
    esp_netif_ip_info_t ip_info;
    esp_netif_t *eth_netif = esp_netif_get_handle_from_ifkey("ETH_DEF");
    if (eth_netif && esp_netif_get_ip_info(eth_netif, &ip_info) == ESP_OK)
    {
        snprintf(mask_str, sizeof(mask_str), IPSTR, IP2STR(&ip_info.netmask));
    }
    else
    {
        strcpy(mask_str, "0.0.0.0");
    }
    return mask_str;
}

// Функция для получения шлюза Ethernet
const char *getEthGateway()
{
    static char gw_str[16];
    esp_netif_ip_info_t ip_info;
    esp_netif_t *eth_netif = esp_netif_get_handle_from_ifkey("ETH_DEF");
    if (eth_netif && esp_netif_get_ip_info(eth_netif, &ip_info) == ESP_OK)
    {
        snprintf(gw_str, sizeof(gw_str), IPSTR, IP2STR(&ip_info.gw));
    }
    else
    {
        strcpy(gw_str, "0.0.0.0");
    }
    return gw_str;
}

// Функция для получения DNS-адресов Ethernet
const char *getEthDns1()
{
    static char dns_str[16];
    esp_netif_dns_info_t dns_info;
    esp_netif_t *eth_netif = esp_netif_get_handle_from_ifkey("ETH_DEF");
    if (eth_netif && esp_netif_get_dns_info(eth_netif, ESP_NETIF_DNS_MAIN, &dns_info) == ESP_OK)
    {
        snprintf(dns_str, sizeof(dns_str), IPSTR, IP2STR(&dns_info.ip.u_addr.ip4));
    }
    else
    {
        strcpy(dns_str, "0.0.0.0");
    }
    return dns_str;
}

const char *getEthDns2()
{
    static char dns_str[16];
    esp_netif_dns_info_t dns_info;
    esp_netif_t *eth_netif = esp_netif_get_handle_from_ifkey("ETH_DEF");
    if (eth_netif && esp_netif_get_dns_info(eth_netif, ESP_NETIF_DNS_BACKUP, &dns_info) == ESP_OK)
    {
        snprintf(dns_str, sizeof(dns_str), IPSTR, IP2STR(&dns_info.ip.u_addr.ip4));
    }
    else
    {
        strcpy(dns_str, "0.0.0.0");
    }
    return dns_str;
}

// Функция для получения IPv6-адреса Ethernet
const char *getEthIPv6Address()
{
    static char ipv6_str[40];
    esp_ip6_addr_t ipv6;
    esp_netif_t *eth_netif = esp_netif_get_handle_from_ifkey("ETH_DEF");
    if (eth_netif && esp_netif_get_ip6_linklocal(eth_netif, &ipv6) == ESP_OK)
    {
        snprintf(ipv6_str, sizeof(ipv6_str), IPV6STR, IPV62STR(ipv6));
    }
    else
    {
        strcpy(ipv6_str, "::");
    }
    return ipv6_str;
}