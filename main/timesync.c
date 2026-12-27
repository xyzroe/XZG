#include "timesync.h"
#include "per.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "const/zones.h"
#include <time.h>
#include "lwip/ip_addr.h"

#define TAG "timesync"
#define VALID_AFTER 1700000000 // 2023-11-14

extern NetworkConfigStruct networkCfg;
extern SystemConfigStruct systemCfg;

static bool s_sntp_on;
static bool s_valid;

size_t tz_count(void) { return sizeof(timeZones) / sizeof(timeZones[0]); }

const char *tz_name(size_t i) { return i < tz_count() ? timeZones[i].zone : NULL; }

static const char *tz_posix_for_zone(const char *name)
{
    if (!name)
        return NULL;
    for (size_t i = 0; i < sizeof(timeZones) / sizeof(timeZones[0]); i++)
    {
        if (strcmp(timeZones[i].zone, name) == 0)
            return timeZones[i].gmtOffset;
    }
    return NULL;
}

bool timesync_valid(void) { return time(NULL) > VALID_AFTER; }

void timesync_local_str(char *out, size_t n)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char *s = asctime_r(&tm, out); // out must have >= 26 bytes
    (void)s;
    size_t l = strlen(out);
    if (l && out[l - 1] == '\n')
        out[l - 1] = 0;
    (void)n;
}

static void apply_tz(void)
{
    const char *posix = tz_posix_for_zone(systemCfg.timeZone);
    if (!posix)
    {
        // allow a raw POSIX TZ string stored in the config
        posix = strpbrk(systemCfg.timeZone, "0123456789") ? systemCfg.timeZone : "UTC0";
    }
    setenv("TZ", posix, 1);
    tzset();
    ESP_LOGI(TAG, "time zone %s -> %s", systemCfg.timeZone, posix);
}

static void xzg_sntp_restart(void)
{
    if (s_sntp_on)
    {
        esp_netif_sntp_deinit();
        s_sntp_on = false;
    }
    const char *s1 = networkCfg.ntpServ1[0] ? networkCfg.ntpServ1 : NTP_SERV_1;
    const char *s2 = networkCfg.ntpServ2[0] ? networkCfg.ntpServ2 : NTP_SERV_2;
    // 3 lwIP slots: 0 = filled by lwIP from the DHCP lease (option 42), must have NO name (a name beats an address);
    // 1/2 = the static fallbacks from the settings. lwIP clears/overwrites only slot 0 for DHCP, so the fallbacks survive.
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(3, ESP_SNTP_SERVER_LIST(NULL, s1, s2));
    cfg.start = true;
    cfg.server_from_dhcp = networkCfg.ntpDhcp;
    if (!networkCfg.ntpDhcp)
        esp_sntp_setserver(0, NULL); // auto selection is off: drop a server left over from an earlier lease
    if (esp_netif_sntp_init(&cfg) == ESP_OK)
    {
        s_sntp_on = true;
        ESP_LOGI(TAG, "SNTP: %s, %s%s", s1, s2, networkCfg.ntpDhcp ? " (+ NTP server from DHCP when the lease has one)" : " (DHCP NTP off)");
    }
}

static void ip_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == IP_EVENT_GOT_IP6 &&
        esp_netif_ip6_get_addr_type(&((ip_event_got_ip6_t *)data)->ip6_info.ip) == ESP_IP6_ADDR_IS_LINK_LOCAL)
        return; // NTP needs a routable IPv6 address
    // the DHCP-provided address lives in lwIP slot 0 and survives deinit/init (init only sets names): restart is safe
    xzg_sntp_restart(); // a new address -> ask again right away
    if (networkCfg.ntpDhcp)
    {
        const ip_addr_t *d = esp_sntp_getserver(0);
        if (d && !ip_addr_isany(d))
            ESP_LOGI(TAG, "SNTP: server from DHCP %s (fallbacks stay in slots 1/2)", ipaddr_ntoa(d));
        else
            ESP_LOGI(TAG, "SNTP: DHCP lease has no NTP server, using the configured ones");
    }
}

static void night_eval(void)
{
    if (!systemCfg.nmEnable || !timesync_valid())
    {
        per_night(false);
        return;
    }
    int s, e;
    if (!tz_parse_hhmm(systemCfg.nmStart, &s) || !tz_parse_hhmm(systemCfg.nmEnd, &e))
    {
        per_night(false);
        return;
    }
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    per_night(tz_in_window(tm.tm_hour * 60 + tm.tm_min, s, e));
}

static void tick_task(void *arg)
{
    for (;;)
    {
        bool v = timesync_valid();
        if (v != s_valid)
        {
            s_valid = v;
            char b[32];
            timesync_local_str(b, sizeof(b));
            ESP_LOGW(TAG, "time %s: %s", v ? "synchronized" : "lost", b);
        }
        night_eval();
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}

void timesync_apply(void)
{
    apply_tz();
    xzg_sntp_restart();
    night_eval();
}

void timesync_start(void)
{
    apply_tz();
    xzg_sntp_restart();
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, ip_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, ip_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_GOT_IP6, ip_event, NULL)); // IPv6-only: SLAAC/static
    xTaskCreate(tick_task, "timesync", 2048, NULL, 3, NULL);
}
