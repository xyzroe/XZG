#include "net.h"
#include <string.h>
#include <stdio.h>
#include <time.h>
#include "esp_log.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "esp_eth.h"
#if __has_include("esp_eth_mac_w5500.h")   /* component espressif/w5500, only pulled in for the ESP32-S3 */
#define NET_W5500 1
#include "esp_eth_mac_w5500.h"
#include "esp_eth_phy_w5500.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#else
#define NET_W5500 0
#include "esp_eth_phy_lan87xx.h"
#include "esp_eth_phy_ip101.h"
#include "esp_eth_phy_rtl8201.h"
#include "esp_eth_phy_dp83848.h"
#include "esp_eth_phy_ksz80xx.h"
#endif
#include "sdkconfig.h"
#include "esp_timer.h"
#include "lwip/ip4_addr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

static EventGroupHandle_t s_ev;
#ifdef CONFIG_XZG_LDR_PROFILE_LOADER
#define NET_AP_PREFIX "XZG-LOADER-"
#else
#define NET_AP_PREFIX "XZG-BRIDGE-"
#endif
#define EV_IP   BIT0
#define EV_AP   BIT1
static esp_netif_t *s_eth_if, *s_sta_if, *s_ap_if;
static esp_timer_handle_t s_ap_timer;
static bool s_wifi_on;
static char s_desc[48] = "-", s_phy[12] = "-";

struct ipcfg { bool dhcp; esp_netif_ip_info_t ip; esp_ip4_addr_t dns1, dns2; };

static void ip_from(const cJSON *o, const char *k, esp_ip4_addr_t *a)
{
    const cJSON *i = cJSON_GetObjectItem(o, k);
    a->addr = (cJSON_IsString(i) && i->valuestring) ? esp_ip4addr_aton(i->valuestring) : 0;
}

static void load_ip(const cJSON *n, const char *pfx, struct ipcfg *c)
{
    char k[16];
    snprintf(k, sizeof k, "%sDhcp", pfx);
    const cJSON *d = cJSON_GetObjectItem(n, k);
    c->dhcp = !cJSON_IsBool(d) || cJSON_IsTrue(d);
    snprintf(k, sizeof k, "%sIp", pfx);   ip_from(n, k, &c->ip.ip);
    snprintf(k, sizeof k, "%sMask", pfx); ip_from(n, k, &c->ip.netmask);
    snprintf(k, sizeof k, "%sGate", pfx); ip_from(n, k, &c->ip.gw);
    snprintf(k, sizeof k, "%sDns1", pfx); ip_from(n, k, &c->dns1);
    snprintf(k, sizeof k, "%sDns2", pfx); ip_from(n, k, &c->dns2);
    if (!c->ip.ip.addr) c->dhcp = true;   /* static without an address: DHCP */
}

static void apply_ip(esp_netif_t *nif, const struct ipcfg *c)
{
    if (c->dhcp) return;
    esp_netif_dhcpc_stop(nif);
    esp_netif_set_ip_info(nif, &c->ip);
    esp_netif_dns_info_t d = {0};
    d.ip.type = ESP_IPADDR_TYPE_V4;
    if (c->dns1.addr) { d.ip.u_addr.ip4 = c->dns1; esp_netif_set_dns_info(nif, ESP_NETIF_DNS_MAIN, &d); }
    if (c->dns2.addr) { d.ip.u_addr.ip4 = c->dns2; esp_netif_set_dns_info(nif, ESP_NETIF_DNS_BACKUP, &d); }
}

static struct ipcfg s_eth_ip, s_sta_ip;

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT && (id == IP_EVENT_ETH_GOT_IP || id == IP_EVENT_STA_GOT_IP)) {
        ip_event_got_ip_t *e = data;
        snprintf(s_desc, sizeof s_desc, "%s " IPSTR, id == IP_EVENT_ETH_GOT_IP ? "eth" : "wifi", IP2STR(&e->ip_info.ip));
        printf("bridge: network up: %s\n", s_desc);
        xEventGroupSetBits(s_ev, EV_IP);
        esp_timer_stop(s_ap_timer);
    } else if (base == ETH_EVENT && id == ETHERNET_EVENT_CONNECTED) {
        if (!s_eth_ip.dhcp) {   /* static: no GOT_IP from DHCP, the netif posts it after set_ip_info on link up */
            xEventGroupSetBits(s_ev, EV_IP);
            snprintf(s_desc, sizeof s_desc, "eth " IPSTR, IP2STR(&s_eth_ip.ip.ip));
        }
    } else if (base == WIFI_EVENT && (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED)) {
        static uint8_t why;   /* say it once: 201 = network not found (e.g. 5 GHz only), 15/202/204 = password */
        if (id == WIFI_EVENT_STA_DISCONNECTED && why != ((wifi_event_sta_disconnected_t *)data)->reason) {
            why = ((wifi_event_sta_disconnected_t *)data)->reason;
            printf("bridge: Wi-Fi: not connected, reason %u\n", why);
        }
        if (s_sta_if) esp_wifi_connect();   /* driver retries are event driven; no loop here */
    }
}

static void start_ap(void *arg)
{
    if (xEventGroupGetBits(s_ev) & (EV_IP | EV_AP)) return;
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    if (!s_ap_if) s_ap_if = esp_netif_create_default_wifi_ap();
    if (!s_wifi_on) {
        wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
        ic.wifi_task_stack_size = 6144;   /* WPA3 off -> IDF default 3072 overflows in the WPA2 handshake (software SHA/PBKDF2) */
        esp_wifi_init(&ic);
        esp_wifi_set_storage(WIFI_STORAGE_RAM);
        s_wifi_on = true;
    }
    wifi_config_t ap = {0};
    int n = snprintf((char *)ap.ap.ssid, sizeof ap.ap.ssid, NET_AP_PREFIX "%02X%02X", mac[4], mac[5]);
    ap.ap.ssid_len = n;
    ap.ap.max_connection = 2;
    ap.ap.authmode = WIFI_AUTH_OPEN;
    ap.ap.channel = 1;
    esp_wifi_set_mode(s_sta_if ? WIFI_MODE_APSTA : WIFI_MODE_AP);
    esp_wifi_set_config(WIFI_IF_AP, &ap);
    esp_wifi_start();
    snprintf(s_desc, sizeof s_desc, "ap %s 192.168.4.1", (char *)ap.ap.ssid);
    printf("bridge: no network after %d s, AP %s up (http://192.168.4.1)\n", NET_AP_AFTER_MS / 1000, (char *)ap.ap.ssid);
    xEventGroupSetBits(s_ev, EV_AP);
}

static int num(const cJSON *o, const char *k, int def)
{
    const cJSON *i = cJSON_GetObjectItem(o, k);
    return cJSON_IsNumber(i) ? i->valueint : def;
}

#if NET_W5500   /* chips without an EMAC (ESP32-S3); same keys and defaults as the app: main/board.c, main/eth.c */
static esp_eth_handle_t eth_driver(const cJSON *e, const char *phyn)
{
    int host = num(e, "host", 2) - 1, irq = num(e, "int", -1), mhz = num(e, "mhz", 20);
    spi_bus_config_t bus = {.sclk_io_num = num(e, "sclk", -1), .mosi_io_num = num(e, "mosi", -1), .miso_io_num = num(e, "miso", -1),
                            .quadwp_io_num = -1, .quadhd_io_num = -1};
    spi_device_interface_config_t dev = {.mode = 0, .clock_speed_hz = (mhz > 0 ? mhz : 20) * 1000000, .queue_size = 20,
                                         .spics_io_num = num(e, "cs", -1)};
    if (strcmp(phyn, "W5500") || bus.sclk_io_num < 0 || bus.mosi_io_num < 0 || bus.miso_io_num < 0 || dev.spics_io_num < 0) return NULL;
    if (spi_bus_initialize(host, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return NULL;
    if (irq >= 0 && gpio_install_isr_service(0) != ESP_OK) irq = -1;
    eth_w5500_config_t w = ETH_W5500_DEFAULT_CONFIG(host, &dev);
    w.int_gpio_num = irq;
    if (irq < 0) w.poll_period_ms = 10;
    eth_mac_config_t mc = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t pc = ETH_PHY_DEFAULT_CONFIG();
    pc.phy_addr = num(e, "addr", -1) < 0 ? 1 : num(e, "addr", 1);
    pc.reset_gpio_num = num(e, "pwr", -1);
    esp_eth_mac_t *mac = esp_eth_mac_new_w5500(&w, &mc);
    esp_eth_phy_t *phy = esp_eth_phy_new_w5500(&pc);
#else
static esp_eth_handle_t eth_driver(const cJSON *e, const char *phyn)
{
    const cJSON *clk = cJSON_GetObjectItem(e, "clk");
    eth_esp32_emac_config_t emac = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    emac.smi_gpio.mdc_num = num(e, "mdc", -1);
    emac.smi_gpio.mdio_num = num(e, "mdio", -1);
    if (emac.smi_gpio.mdc_num < 0 || emac.smi_gpio.mdio_num < 0) return NULL;
    const char *c = cJSON_IsString(clk) ? clk->valuestring : "0_IN";
    int out = !strcmp(c, "0_OUT") ? 0 : !strcmp(c, "16_OUT") ? 16 : !strcmp(c, "17_OUT") ? 17 : -1;
    emac.clock_config.rmii.clock_mode = out < 0 ? EMAC_CLK_EXT_IN : EMAC_CLK_OUT;
    emac.clock_config.rmii.clock_gpio = out < 0 ? 0 : out;
    eth_mac_config_t mc = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t pc = ETH_PHY_DEFAULT_CONFIG();
    pc.phy_addr = num(e, "addr", -1) < 0 ? ESP_ETH_PHY_ADDR_AUTO : num(e, "addr", 0);
    pc.reset_gpio_num = num(e, "pwr", -1);
    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&emac, &mc);
    /* Same drivers as the app (main/eth.c), not the generic one: that has no pause after the reset / power pin goes high. With
       a pin that switches the power of the PHY (T-ETH-Lite: RTL8201, GPIO12) the PHY would not answer yet. */
    esp_eth_phy_t *phy = !strcmp(phyn, "LAN8720") ? esp_eth_phy_new_lan87xx(&pc) : !strcmp(phyn, "IP101") ? esp_eth_phy_new_ip101(&pc) :
                         !strcmp(phyn, "RTL8201") ? esp_eth_phy_new_rtl8201(&pc) : !strcmp(phyn, "DP83848") ? esp_eth_phy_new_dp83848(&pc) :
                         !strncmp(phyn, "KSZ80", 5) ? esp_eth_phy_new_ksz80xx(&pc) : NULL;
    if (!phy) {
        pc.hw_reset_assert_time_us = 10000;
        pc.post_hw_reset_delay_ms = 300;
        phy = esp_eth_phy_new_generic(&pc);
    }
#endif
    esp_eth_handle_t h = NULL;
    esp_eth_config_t cfg = ETH_DEFAULT_CONFIG(mac, phy);
    if (!mac || !phy || esp_eth_driver_install(&cfg, &h) != ESP_OK) {
        if (mac) mac->del(mac);
        if (phy) phy->del(phy);
        return NULL;
    }
#if NET_W5500
    uint8_t m[6];   /* no MAC address of its own */
    esp_read_mac(m, ESP_MAC_ETH);
    esp_eth_ioctl(h, ETH_CMD_S_MAC_ADDR, m);
#endif
    return h;
}

static void eth_start(const cJSON *hw)
{
    const cJSON *e = cJSON_GetObjectItem(hw, "eth"), *p = cJSON_GetObjectItem(e, "phy");
    const char *phyn = cJSON_IsString(p) ? p->valuestring : "LAN8720";
    if (!cJSON_IsObject(e)) return;
    esp_eth_handle_t h = NULL;
    for (int i = 0; i < 3 && !(h = eth_driver(e, phyn)); i++) vTaskDelay(pdMS_TO_TICKS(500));   /* the PHY did not answer */
    if (!h) { printf("bridge: ETH install failed (phy %s)\n", phyn); return; }
    esp_netif_config_t nc = ESP_NETIF_DEFAULT_ETH();
    s_eth_if = esp_netif_new(&nc);
    esp_netif_attach(s_eth_if, esp_eth_new_netif_glue(h));
    apply_ip(s_eth_if, &s_eth_ip);
    strlcpy(s_phy, phyn, sizeof s_phy);
    esp_eth_start(h);
    printf("bridge: ETH started (%s, %s)\n", phyn, s_eth_ip.dhcp ? "dhcp" : "static");
}

static void sta_start(const cJSON *n)
{
    const cJSON *en = cJSON_GetObjectItem(n, "wifiEnbl"), *ssid = cJSON_GetObjectItem(n, "wifiSsid"), *pw = cJSON_GetObjectItem(n, "wifiPass");
    if (!cJSON_IsTrue(en) || !cJSON_IsString(ssid) || !ssid->valuestring[0]) return;
    s_sta_if = esp_netif_create_default_wifi_sta();
    apply_ip(s_sta_if, &s_sta_ip);
    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
    ic.wifi_task_stack_size = 6144;
    esp_wifi_init(&ic);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);   /* never touch the legacy "nvs.net80211" data */
    s_wifi_on = true;
    wifi_config_t w = {0};
    strlcpy((char *)w.sta.ssid, ssid->valuestring, sizeof w.sta.ssid);
    if (cJSON_IsString(pw)) strlcpy((char *)w.sta.password, pw->valuestring, sizeof w.sta.password);
    w.sta.threshold.authmode = WIFI_AUTH_OPEN;
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_set_config(WIFI_IF_STA, &w);
    esp_wifi_start();
    printf("bridge: Wi-Fi STA started (ssid %s, %s)\n", ssid->valuestring, s_sta_ip.dhcp ? "dhcp" : "static");
}

void net_start(const cJSON *network, const cJSON *hw)
{
    s_ev = xEventGroupCreate();
    esp_netif_init();
    esp_event_loop_create_default();
    esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    load_ip(network, "eth", &s_eth_ip);
    load_ip(network, "wifi", &s_sta_ip);
    const cJSON *ee = cJSON_GetObjectItem(network, "ethEnbl");
    if (hw && (!network || !cJSON_IsFalse(ee))) eth_start(hw);
    if (network) sta_start(network);
    esp_timer_create_args_t ta = {.callback = start_ap, .name = "ap_fallback"};
    esp_timer_create(&ta, &s_ap_timer);
    esp_timer_start_once(s_ap_timer, (uint64_t)NET_AP_AFTER_MS * 1000);
    /* SNTP: imported servers, else pool.ntp.org; DHCP-provided servers are ignored on purpose (keep it simple) */
    const cJSON *n1 = cJSON_GetObjectItem(network, "ntpServ1");
    static char srv[64] = "pool.ntp.org";
    if (cJSON_IsString(n1) && n1->valuestring[0]) strlcpy(srv, n1->valuestring, sizeof srv);
    esp_sntp_config_t sc = ESP_NETIF_SNTP_DEFAULT_CONFIG(srv);
    esp_netif_sntp_init(&sc);
}

void net_radio(bool on)
{
    if (!on && s_ap_timer) esp_timer_stop(s_ap_timer);
    if (!s_wifi_on) return;
    if (on) esp_wifi_start(); else esp_wifi_stop();
}

bool net_wait_ip(uint32_t ms)
{
    return xEventGroupWaitBits(s_ev, EV_IP, pdFALSE, pdFALSE, pdMS_TO_TICKS(ms)) & EV_IP;
}

bool net_wait_time(uint32_t ms)
{
    if (time(NULL) > 1704067200) return true;
    esp_netif_sntp_sync_wait(pdMS_TO_TICKS(ms));
    return time(NULL) > 1704067200;
}

void net_describe(char *out, int len) { strlcpy(out, s_desc, len); }

const char *net_phy(void) { return s_phy; }
