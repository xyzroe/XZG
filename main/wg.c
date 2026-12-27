#include "wg.h"
#include "config.h"
#include "timesync.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_netif.h"
#include "esp_netif_net_stack.h"
#include "mbedtls/base64.h"
#include "lwip/netdb.h"
#include "lwip/tcpip.h"
#include "wireguardif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TAG "wg"

extern VpnConfigStruct vpnCfg;

#define POLL_S 2
#define RECONNECT_S 120

static struct netif s_netif, *s_nif;
static struct wireguardif_init_data s_init;
static struct wireguardif_peer s_peer;
static uint8_t s_psk[32];
static uint8_t s_peer_idx = WIREGUARDIF_INVALID_INDEX;
static volatile bool s_up, s_connected;
static volatile uint32_t s_connected_ms;

void wg_stats(wg_stats_t *out)
{
    out->up = s_up;
    out->connected = s_connected;
    out->connected_ms = s_connected_ms;
}

// Runs in the lwIP thread: the library keeps its state unlocked.
static void up_cb(void *arg)
{
    s_nif = netif_add(&s_netif, &vpnCfg.wgLocalIP, &vpnCfg.wgLocalSubnet, &vpnCfg.wgLocalGateway, &s_init, wireguardif_init, ip_input);
    if (!s_nif)
    {
        return;
    }
    s_nif->mtu = 1420; // library default 1280 is for Tailscale
#if LWIP_IPV6
    s_nif->mtu6 = 1420;
#endif
    netif_set_up(s_nif);
    if (vpnCfg.wgMakeDefault)
    {
        netif_set_default(s_nif);
    }
    if (wireguardif_add_peer(s_nif, &s_peer, &s_peer_idx) == ERR_OK && s_peer_idx != WIREGUARDIF_INVALID_INDEX)
    {
        wireguardif_connect(s_nif, s_peer_idx);
    }
    s_up = true;
}

static void poll_cb(void *arg)
{
    static uint8_t down;
    s_connected = s_up && wireguardif_peer_is_up(s_nif, s_peer_idx, NULL, NULL) == ERR_OK;
    down = s_connected ? 0 : down + 1;
    if (s_up && down >= RECONNECT_S / POLL_S) // the library gives up after ~90 s without an answer
    {
        down = 0;
        wireguardif_connect(s_nif, s_peer_idx);
    }
}

static void poll_timer(void *arg)
{
    static bool was;
    bool on = s_connected;
    if (on != was)
    {
        was = on;
        s_connected_ms = on ? (uint32_t)(esp_timer_get_time() / 1000) : 0;
        ESP_LOGI(TAG, "peer %s", on ? "up" : "down");
    }
    tcpip_callback(poll_cb, NULL);
}

static bool b64_key(const char *in, uint8_t *out)
{
    size_t n = 0;
    return in[0] && mbedtls_base64_decode(out, 32, &n, (const unsigned char *)in, strlen(in)) == 0 && n == 32;
}

static void wg_task(void *arg)
{
    // Bring-up needs wall-clock time (handshake timestamps) and an IP on the netif that carries the endpoint.
    // The WireGuard component (fugo101/wireguard_lwip 2.0.x) only has an IPv4 underlay and IPv4 tunnel addresses, so
    // this stays IPv4: on an IPv6-only network the tunnel waits here (docs/IPV6.md).
    esp_netif_t *def;
    esp_netif_ip_info_t ip = {0};
    while (!timesync_valid() || !(def = esp_netif_get_default_netif()) ||
           esp_netif_get_ip_info(def, &ip) != ESP_OK || !ip.ip.addr)
    {
        vTaskDelay(pdMS_TO_TICKS(2000));
    }

    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM}, *res = NULL;
    while (getaddrinfo(vpnCfg.wgEndAddr, NULL, &hints, &res) != 0 || !res)
    {
        ESP_LOGW(TAG, "cannot resolve %s", vpnCfg.wgEndAddr);
        vTaskDelay(pdMS_TO_TICKS(10000));
    }

    s_init.private_key = vpnCfg.wgLocalPrivKey;
    s_init.listen_port = vpnCfg.wgLocalPort ? vpnCfg.wgLocalPort : WIREGUARDIF_DEFAULT_PORT;
    s_init.bind_netif = esp_netif_get_netif_impl(def); // endpoint traffic must not enter the tunnel itself (0.0.0.0/0)

    wireguardif_peer_init(&s_peer);
    s_peer.public_key = vpnCfg.wgEndPubKey;
    s_peer.preshared_key = b64_key(vpnCfg.wgPreSharedKey, s_psk) ? s_psk : NULL;
    ip_addr_copy_from_ip4(s_peer.allowed_ip, vpnCfg.wgAllowedIP);
    ip_addr_copy_from_ip4(s_peer.allowed_mask, vpnCfg.wgAllowedMask);
    ip_addr_set_ip4_u32(&s_peer.endpoint_ip, ((struct sockaddr_in *)res->ai_addr)->sin_addr.s_addr);
    s_peer.endport_port = vpnCfg.wgEndPort ? vpnCfg.wgEndPort : WIREGUARDIF_DEFAULT_PORT;
    s_peer.keep_alive = vpnCfg.wgKeepalive;
    freeaddrinfo(res);

    tcpip_callback(up_cb, NULL);
    ESP_LOGI(TAG, "tunnel %s -> %s:%u", ip4addr_ntoa(&vpnCfg.wgLocalIP), vpnCfg.wgEndAddr, s_peer.endport_port);

    const esp_timer_create_args_t args = {.callback = poll_timer, .name = "wg", .skip_unhandled_events = true};
    esp_timer_handle_t t;
    if (esp_timer_create(&args, &t) != ESP_OK || esp_timer_start_periodic(t, POLL_S * 1000000ULL) != ESP_OK)
    {
        ESP_LOGE(TAG, "timer failed");
    }
    vTaskDelete(NULL);
}

void wg_start(void)
{
    if (vpnCfg.wgEnable && vpnCfg.wgLocalPrivKey[0] && vpnCfg.wgEndPubKey[0] && vpnCfg.wgEndAddr[0])
    {
        xTaskCreate(wg_task, "wg", 4096, NULL, 4, NULL);
    }
}
