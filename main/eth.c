#include "eth.h"
#include "board.h"
#include "wifi.h"
#include "net6.h"
#include "esp_mac.h"
#include "soc/soc_caps.h"
#include "esp_netif_br_glue.h"
#include "lwip/netif.h"
#include "lwip/ip_addr.h"
#include "netif/bridgeif.h"
#include "utils/network.h"
#if SOC_EMAC_SUPPORTED // the PHY components exist only for chips with internal EMAC (main/idf_component.yml)
#include "esp_eth_phy_lan87xx.h"
#include "esp_eth_phy_ip101.h"
#include "esp_eth_phy_rtl8201.h"
#include "esp_eth_phy_dp83848.h"
#include "esp_eth_phy_ksz80xx.h"
#endif
// SPI Ethernet (W5500) only where the espressif/w5500 component is pulled in (ESP32-S3, see
// main/idf_component.yml); keeps the SPI master driver out of the ESP32 (EMAC) image.
#if __has_include("esp_eth_mac_w5500.h")
#define XZG_ETH_SPI 1
#include "esp_eth_mac_w5500.h"
#include "esp_eth_phy_w5500.h"
#include "driver/spi_master.h"
#else
#define XZG_ETH_SPI 0
#endif
#include "driver/gpio.h"

extern SysVarsStruct vars;
extern NetworkConfigStruct networkCfg;
extern SystemConfigStruct systemCfg;

#define ETH_RX_STACK 3072 // measured peak 1.2 KB (default 4096)

esp_eth_handle_t eth_handle = NULL;
static esp_netif_t *eth_netif = NULL; // ETH netif, or the bridge netif (br0) that owns the IP in bridge mode
static esp_netif_t *bridge_port = NULL; // the ETH port of the bridge (apMode 2)
#if XZG_ETH_SPI
static spi_device_handle_t spi_dev = NULL; // W5500 SPI device
static int spi_host_in_use = -1;
#endif

static inline bool eth_is_spi(const EthConfig *cfg)
{
    return XZG_ETH_SPI && cfg->phyType == ETH_PHY_W5500;
}

static void eth_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    switch (event_id)
    {
    case ETHERNET_EVENT_CONNECTED:
        vars.connectedEther = true;
        vars.ethSpeed = getEthSpeed();
        if (bridge_port)
        {
            // The bridge glue tries to add the port on ETH start, which can run before the port netif
            // is initialised and then fails silently. Adding twice is harmless (lwIP refuses a port
            // that is already bridged), so make sure it is in now that the link is up.
            esp_netif_bridge_add_port(eth_netif, bridge_port);
        }
        net6_link_up(eth_netif, &networkCfg.eth6); // link-local + SLAAC/static per config (bridge netif in bridge mode)
        wifi_network_up();
        {
            eth_duplex_t dup = ETH_DUPLEX_HALF;
            esp_eth_ioctl(*(esp_eth_handle_t *)event_data, ETH_CMD_G_DUPLEX_MODE, &dup);
            ESP_LOGI(__func__, "link up %d Mbps %s duplex", vars.ethSpeed, dup == ETH_DUPLEX_FULL ? "full" : "half");
        }
        break;
    case ETHERNET_EVENT_DISCONNECTED:
        vars.connectedEther = false;
        ESP_LOGI(__func__, "link down");
        wifi_schedule_ap_fallback(); // cable pulled at runtime: bring the fallback AP up if Wi-Fi is not connected either
        break;
    default:
        break;
    }
}

static void got_ip_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
    ESP_LOGI(__func__, "ip " IPSTR " gw " IPSTR, IP2STR(&event->ip_info.ip), IP2STR(&event->ip_info.gw));
    print_routing_table();
}

static esp_eth_phy_t *create_phy(const EthConfig *cfg)
{
#if XZG_ETH_SPI
    if (eth_is_spi(cfg))
    {
        eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
        phy_config.phy_addr = cfg->addr < 0 ? 1 : cfg->addr;
        phy_config.reset_gpio_num = cfg->pwrPin;
        return esp_eth_phy_new_w5500(&phy_config);
    }
#endif
#if SOC_EMAC_SUPPORTED
    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.phy_addr = cfg->addr < 0 ? ESP_ETH_PHY_ADDR_AUTO : cfg->addr;
    phy_config.reset_gpio_num = cfg->pwrPin;

    switch (cfg->phyType)
    {
    case ETH_PHY_LAN8720:
        return esp_eth_phy_new_lan87xx(&phy_config);
    case ETH_PHY_IP101:
        return esp_eth_phy_new_ip101(&phy_config);
    case ETH_PHY_RTL8201:
        return esp_eth_phy_new_rtl8201(&phy_config);
    case ETH_PHY_DP83848:
        return esp_eth_phy_new_dp83848(&phy_config);
    case ETH_PHY_KSZ80XX:
        return esp_eth_phy_new_ksz80xx(&phy_config);
    case ETH_PHY_TLK110:
    case ETH_PHY_GENERIC:
        return esp_eth_phy_new_generic(&phy_config);
    default:
        return NULL;
    }
#else
    (void)cfg; /* RMII PHYs need the internal EMAC */
    return NULL;
#endif
}

static void spi_release(void)
{
#if XZG_ETH_SPI
    if (spi_dev)
    {
        spi_bus_remove_device(spi_dev);
        spi_dev = NULL;
    }
    if (spi_host_in_use >= 0)
    {
        spi_bus_free((spi_host_device_t)spi_host_in_use);
        spi_host_in_use = -1;
    }
#endif
}

#if XZG_ETH_SPI
static esp_eth_mac_t *create_spi_mac(const EthConfig *cfg)
{
    spi_host_device_t host = (spi_host_device_t)(cfg->spiHost - 1); // SPI2_HOST = 1
    spi_bus_config_t buscfg = {
        .miso_io_num = cfg->misoPin,
        .mosi_io_num = cfg->mosiPin,
        .sclk_io_num = cfg->sclkPin,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
    };
    if (spi_bus_initialize(host, &buscfg, SPI_DMA_CH_AUTO) != ESP_OK)
    {
        return NULL;
    }
    spi_host_in_use = host;
    // the W5500 driver only adds its handler (gpio_isr_handler_add); the GPIO ISR service must be installed
    // here, otherwise INT is silently ignored and RX runs only on the driver's 1 s timeout (~0.5 s avg ping).
    // ESP_ERR_INVALID_STATE = already installed by someone else: fine.
    if (cfg->intPin >= 0)
    {
        esp_err_t e = gpio_install_isr_service(0);
        if (e != ESP_OK && e != ESP_ERR_INVALID_STATE)
        {
            spi_release();
            return NULL;
        }
    }
    spi_device_interface_config_t devcfg = {
        .mode = 0,
        .clock_speed_hz = (cfg->spiMhz ? cfg->spiMhz : 20) * 1000 * 1000,
        .queue_size = 20,
        .spics_io_num = cfg->csPin,
    };
    eth_w5500_config_t w = ETH_W5500_DEFAULT_CONFIG(host, &devcfg);
    w.int_gpio_num = cfg->intPin;
    if (cfg->intPin < 0)
    {
        w.poll_period_ms = 10;
    }
    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    mac_config.rx_task_stack_size = ETH_RX_STACK;
    esp_eth_mac_t *mac = esp_eth_mac_new_w5500(&w, &mac_config);
    if (!mac)
    {
        spi_release();
    }
    return mac;
}
#endif

static esp_eth_mac_t *create_mac(const EthConfig *cfg)
{
#if XZG_ETH_SPI
    if (eth_is_spi(cfg))
    {
        return create_spi_mac(cfg);
    }
#endif
#if SOC_EMAC_SUPPORTED
    eth_esp32_emac_config_t emac = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    emac.smi_gpio.mdc_num = cfg->mdcPin;
    emac.smi_gpio.mdio_num = cfg->mdiPin;
    switch (cfg->clkMode)
    {
    case ETH_CLOCK_GPIO0_IN:
        emac.clock_config.rmii.clock_mode = EMAC_CLK_EXT_IN;
        emac.clock_config.rmii.clock_gpio = 0;
        break;
    case ETH_CLOCK_GPIO0_OUT:
        emac.clock_config.rmii.clock_mode = EMAC_CLK_OUT;
        emac.clock_config.rmii.clock_gpio = 0;
        break;
    case ETH_CLOCK_GPIO16_OUT:
        emac.clock_config.rmii.clock_mode = EMAC_CLK_OUT;
        emac.clock_config.rmii.clock_gpio = 16;
        break;
    case ETH_CLOCK_GPIO17_OUT:
        emac.clock_config.rmii.clock_mode = EMAC_CLK_OUT;
        emac.clock_config.rmii.clock_gpio = 17;
        break;
    }
    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    mac_config.rx_task_stack_size = ETH_RX_STACK;
    return esp_eth_mac_new_esp32(&emac, &mac_config);
#else
    (void)cfg; /* no internal EMAC on this chip (e.g. ESP32-S3); SPI MAC comes with W5500 (WP2) */
    return NULL;
#endif
}

// Installs the driver (which reads the PHY ID over MDIO) and returns ESP_OK if the PHY answered.
static esp_err_t eth_install(const EthConfig *cfg, esp_eth_handle_t *handle)
{
    if (cfg->phyType == ETH_PHY_NONE ||
        (eth_is_spi(cfg) ? (cfg->sclkPin < 0 || cfg->mosiPin < 0 || cfg->misoPin < 0 || cfg->csPin < 0)
                         : (cfg->mdcPin < 0 || cfg->mdiPin < 0)))
    {
        return ESP_ERR_INVALID_ARG;
    }
    esp_eth_mac_t *mac = create_mac(cfg);
    esp_eth_phy_t *phy = create_phy(cfg);
    if (!mac || !phy)
    {
        if (mac)
            mac->del(mac);
        if (phy)
            phy->del(phy);
        spi_release();
        return ESP_FAIL;
    }
    esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
    esp_err_t err = esp_eth_driver_install(&config, handle);
    if (err != ESP_OK)
    {
        mac->del(mac);
        phy->del(phy);
        *handle = NULL;
        spi_release();
        return err;
    }
    if (eth_is_spi(cfg))
    {
        // the W5500 has no burned-in MAC: use the efuse ETH MAC
        uint8_t m[6];
        esp_read_mac(m, ESP_MAC_ETH);
        esp_eth_ioctl(*handle, ETH_CMD_S_MAC_ADDR, m);
    }
    return err;
}

static void eth_uninstall(esp_eth_handle_t handle)
{
    esp_eth_mac_t *mac = NULL;
    esp_eth_phy_t *phy = NULL;
    esp_eth_get_mac_instance(handle, &mac);
    esp_eth_get_phy_instance(handle, &phy);
    if (esp_eth_driver_uninstall(handle) == ESP_OK)
    {
        if (mac)
            mac->del(mac);
        if (phy)
            phy->del(phy);
    }
    spi_release();
}

static void eth_release_pins(const EthConfig *cfg)
{
    const gpio_num_t pins[] = {cfg->pwrPin, cfg->mdcPin, cfg->mdiPin, cfg->sclkPin, cfg->mosiPin, cfg->misoPin, cfg->csPin, cfg->intPin};
    for (int i = 0; i < 8; i++)
    {
        if (pins[i] >= 0 && pins[i] < GPIO_NUM_MAX)
        {
            gpio_reset_pin(pins[i]);
        }
    }
}

esp_err_t eth_probe(const EthConfig *cfg)
{
    esp_eth_handle_t handle = NULL;
    esp_err_t err = eth_install(cfg, &handle);
    if (err == ESP_OK)
    {
        eth_uninstall(handle);
    }
    eth_release_pins(cfg);
    vTaskDelay(pdMS_TO_TICKS(50));
    return err;
}

static void eth_apply_static_ip(void)
{
    if (networkCfg.ethDhcp)
    {
        return;
    }
    esp_netif_dhcpc_stop(eth_netif);
    esp_netif_ip_info_t ip = {0};
    ip.ip.addr = networkCfg.ethIp.addr;
    ip.netmask.addr = networkCfg.ethMask.addr;
    ip.gw.addr = networkCfg.ethGate.addr;
    esp_netif_set_ip_info(eth_netif, &ip);
    esp_netif_dns_info_t dns = {0};
    dns.ip.type = ESP_IPADDR_TYPE_V4;
    dns.ip.u_addr.ip4.addr = networkCfg.ethDns1.addr;
    esp_netif_set_dns_info(eth_netif, ESP_NETIF_DNS_MAIN, &dns);
    dns.ip.u_addr.ip4.addr = networkCfg.ethDns2.addr;
    esp_netif_set_dns_info(eth_netif, ESP_NETIF_DNS_BACKUP, &dns);
}

bool eth_start(const EthConfig *cfg)
{
    if (eth_handle != NULL)
    {
        ESP_LOGW(__func__, "already started");
        return true;
    }
    esp_err_t err = eth_install(cfg, &eth_handle);
    if (err != ESP_OK)
    {
        ESP_LOGE(__func__, "init failed (%s): %s addr %d mdc %d mdio %d pwr %d clk %s", esp_err_to_name(err),
                 board_phy_name(cfg->phyType), cfg->addr, cfg->mdcPin, cfg->mdiPin, cfg->pwrPin, board_clk_name(cfg->clkMode));
        eth_release_pins(cfg);
        return false;
    }

    bool bridge = networkCfg.apMode == AP_MODE_BRIDGE;
    if (bridge)
    {
        // ETH and the AP become ports of one lwIP bridge; the bridge netif carries the IP (DHCP or static)
        esp_netif_inherent_config_t port_cfg = ESP_NETIF_INHERENT_DEFAULT_ETH();
        port_cfg.flags = 0; // ports to be bridged need zero flags
        esp_netif_config_t port_netif_cfg = {.base = &port_cfg, .stack = ESP_NETIF_NETSTACK_DEFAULT_ETH};
        esp_netif_t *port = esp_netif_new(&port_netif_cfg);
        bridge_port = port;

        uint8_t mac[6];
        esp_read_mac(mac, ESP_MAC_ETH);
        esp_eth_ioctl(eth_handle, ETH_CMD_S_MAC_ADDR, mac);

        bridgeif_config_t br_cfg = {.max_fdb_dyn_entries = 16, .max_fdb_sta_entries = 2, .max_ports = 2};
        esp_netif_inherent_config_t br_inh = ESP_NETIF_INHERENT_DEFAULT_BR();
        br_inh.bridge_info = &br_cfg;
        memcpy(br_inh.mac, mac, 6);
        esp_netif_config_t br_netif_cfg = {.base = &br_inh, .stack = ESP_NETIF_NETSTACK_DEFAULT_BR};
        eth_netif = esp_netif_new(&br_netif_cfg);

        esp_netif_br_glue_handle_t glue = esp_netif_br_glue_new();
        ESP_ERROR_CHECK(esp_netif_attach(port, esp_eth_new_netif_glue(eth_handle)));
        ESP_ERROR_CHECK(esp_netif_br_glue_add_port(glue, port));
        if (wifi_bridge_add_ap_port(glue) != ESP_OK)
        {
            ESP_LOGE(__func__, "bridge AP port failed");
        }
        ESP_ERROR_CHECK(esp_netif_attach(eth_netif, glue));
        bool promisc = true; // the lwIP bridge forwards by MAC, so the MAC must pass everything
        esp_eth_ioctl(eth_handle, ETH_CMD_S_PROMISCUOUS, &promisc);
        ESP_LOGI(__func__, "bridge mode");
    }
    else
    {
        esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
        eth_netif = esp_netif_new(&netif_cfg);
        ESP_ERROR_CHECK(esp_netif_attach(eth_netif, esp_eth_new_netif_glue(eth_handle)));
    }
    // LAN wins the default route while the cable is up; Wi-Fi STA takes over on a link loss
    esp_netif_set_route_prio(eth_netif, 30);
    if (systemCfg.deviceId[0])
    {
        esp_netif_set_hostname(eth_netif, systemCfg.deviceId);
    }
    eth_apply_static_ip();

    ESP_ERROR_CHECK(esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, &eth_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, &got_ip_event_handler, NULL));
    ESP_ERROR_CHECK(esp_eth_start(eth_handle));

    const char *mac_str = getEthMacAddress();
    if (mac_str)
    {
        strlcpy(vars.ethMac, mac_str, sizeof(vars.ethMac));
    }
    ESP_LOGI(__func__, "up mac %s", vars.ethMac);
    return true;
}

const char *getEthMacAddress()
{
    uint8_t mac_addr[6];
    esp_err_t ret = esp_eth_ioctl(eth_handle, ETH_CMD_G_MAC_ADDR, mac_addr);
    if (ret != ESP_OK)
    {
        ESP_LOGE(__func__, "MAC read failed: %s", esp_err_to_name(ret));
        return NULL;
    }
    static char mac_str[18];
    snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac_addr[0], mac_addr[1], mac_addr[2],
             mac_addr[3], mac_addr[4], mac_addr[5]);

    return mac_str;
}

// Функция для получения скорости Ethernet
uint8_t getEthSpeed()
{
    eth_speed_t speed;
    if (eth_handle == NULL)
    {
        return 0;
    }
    esp_err_t ret = esp_eth_ioctl(eth_handle, ETH_CMD_G_SPEED, &speed);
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
// DNS server as text: IPv4 dotted or compressed IPv6 (an RDNSS server is often fe80::...)
static const char *dns_fmt(esp_netif_dns_type_t t, char *buf, size_t n)
{
    esp_netif_dns_info_t d;
    if (!eth_netif || esp_netif_get_dns_info(eth_netif, t, &d) != ESP_OK)
        snprintf(buf, n, "0.0.0.0");
    else if (d.ip.type == ESP_IPADDR_TYPE_V6)
    {
        ip_addr_t a;
        IP_ADDR6(&a, d.ip.u_addr.ip6.addr[0], d.ip.u_addr.ip6.addr[1], d.ip.u_addr.ip6.addr[2], d.ip.u_addr.ip6.addr[3]);
        if (!ipaddr_ntoa_r(&a, buf, n))
            snprintf(buf, n, "::");
        for (char *c = buf; *c; c++) // lwIP prints upper case; addresses read better in lower case
            if (*c >= 'A' && *c <= 'F')
                *c += 'a' - 'A';
    }
    else
        snprintf(buf, n, IPSTR, IP2STR(&d.ip.u_addr.ip4));
    return buf;
}

const char *getEthDns1()
{
    static char s[48];
    return dns_fmt(ESP_NETIF_DNS_MAIN, s, sizeof(s));
}

const char *getEthDns2()
{
    static char s[48];
    return dns_fmt(ESP_NETIF_DNS_BACKUP, s, sizeof(s));
}

// Функция для получения IPv6-адреса Ethernet
// Best IPv6 address (global, else ULA, else link-local); "::" when none
const char *getEthIPv6Address()
{
    static char ipv6_str[48];
    if (!net6_netif_best_addr(eth_netif, ipv6_str, sizeof(ipv6_str)))
        strcpy(ipv6_str, "::");
    return ipv6_str;
}
esp_netif_t *eth_get_netif(void) { return eth_netif; }
