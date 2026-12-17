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
#include "esp_eth_phy_lan87xx.h"
#include "esp_timer.h"
#include "lwip/ip4_addr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

static EventGroupHandle_t s_ev;
#define EV_IP   BIT0
#define EV_AP   BIT1
static esp_netif_t *s_eth_if, *s_sta_if, *s_ap_if;
static esp_timer_handle_t s_ap_timer;
static bool s_wifi_on;
static char s_desc[48] = "-";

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
    int n = snprintf((char *)ap.ap.ssid, sizeof ap.ap.ssid, "XZG-BRIDGE-%02X%02X", mac[4], mac[5]);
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

static void eth_start(const cJSON *hw)
{
    const cJSON *e = cJSON_GetObjectItem(hw, "eth");
    const cJSON *mdc = cJSON_GetObjectItem(e, "mdc"), *mdio = cJSON_GetObjectItem(e, "mdio");
    if (!cJSON_IsNumber(mdc) || !cJSON_IsNumber(mdio) || mdc->valueint < 0 || mdio->valueint < 0) return;
    const cJSON *addr = cJSON_GetObjectItem(e, "addr"), *pwr = cJSON_GetObjectItem(e, "pwr");
    const cJSON *clk = cJSON_GetObjectItem(e, "clk"), *phyn = cJSON_GetObjectItem(e, "phy");
    eth_esp32_emac_config_t emac = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    emac.smi_gpio.mdc_num = mdc->valueint;
    emac.smi_gpio.mdio_num = mdio->valueint;
    const char *c = cJSON_IsString(clk) ? clk->valuestring : "0_IN";
    if (!strcmp(c, "0_OUT"))       { emac.clock_config.rmii.clock_mode = EMAC_CLK_OUT; emac.clock_config.rmii.clock_gpio = 0; }
    else if (!strcmp(c, "16_OUT")) { emac.clock_config.rmii.clock_mode = EMAC_CLK_OUT; emac.clock_config.rmii.clock_gpio = 16; }
    else if (!strcmp(c, "17_OUT")) { emac.clock_config.rmii.clock_mode = EMAC_CLK_OUT; emac.clock_config.rmii.clock_gpio = 17; }
    else                           { emac.clock_config.rmii.clock_mode = EMAC_CLK_EXT_IN; emac.clock_config.rmii.clock_gpio = 0; }
    eth_mac_config_t mc = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t pc = ETH_PHY_DEFAULT_CONFIG();
    pc.phy_addr = (cJSON_IsNumber(addr) && addr->valueint >= 0) ? addr->valueint : ESP_ETH_PHY_ADDR_AUTO;
    pc.reset_gpio_num = cJSON_IsNumber(pwr) ? pwr->valueint : -1;
    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&emac, &mc);
    /* LAN8720 driver; every other PHY via the IEEE 802.3 generic driver (link/speed only, enough for the bridge) */
    bool lan = !cJSON_IsString(phyn) || !strcmp(phyn->valuestring, "LAN8720");
    esp_eth_phy_t *phy = lan ? esp_eth_phy_new_lan87xx(&pc) : esp_eth_phy_new_generic(&pc);
    esp_eth_handle_t h = NULL;
    esp_eth_config_t cfg = ETH_DEFAULT_CONFIG(mac, phy);
    if (!mac || !phy || esp_eth_driver_install(&cfg, &h) != ESP_OK) {
        printf("bridge: ETH install failed (phy %s, mdc %d, mdio %d, clk %s)\n", lan ? "LAN8720" : "generic", mdc->valueint, mdio->valueint, c);
        if (mac) mac->del(mac);
        if (phy) phy->del(phy);
        return;
    }
    esp_netif_config_t nc = ESP_NETIF_DEFAULT_ETH();
    s_eth_if = esp_netif_new(&nc);
    esp_netif_attach(s_eth_if, esp_eth_new_netif_glue(h));
    apply_ip(s_eth_if, &s_eth_ip);
    esp_eth_start(h);
    printf("bridge: ETH started (%s, clk %s, %s)\n", lan ? "LAN8720" : "generic PHY", c, s_eth_ip.dhcp ? "dhcp" : "static");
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
