#include "net_mdns.h"
#include "config.h"
#include "const/version.h"
#include "ble_proxy_glue.h"
#include "mdns.h"
#include "esp_log.h"

extern NetworkConfigStruct networkCfg;
extern ThisConfigStruct hwConfig;

void net_mdns_start(void)
{
    esp_err_t err = mdns_init();
    if (err != ESP_OK)
    {
        ESP_LOGE(__func__, "mdns_init failed: %s", esp_err_to_name(err));
        return;
    }
    mdns_hostname_set(networkCfg.hostname);
    mdns_instance_name_set(networkCfg.hostname);

    extern SysVarsStruct vars;
    mdns_txt_item_t txt[] = {
        {"board", hwConfig.board},
        {"serial_number", vars.deviceId},
        {"version", VERSION},
    };
    mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
    mdns_service_add(NULL, "_xzg", "_tcp", 6638, txt, sizeof(txt) / sizeof(txt[0]));
    ble_proxy_glue_mdns();
    ESP_LOGI(__func__, "mDNS: %s.local", networkCfg.hostname);
}
