#include "xzg_zigbee.h"

// TODO(line A): core task, queue (CONFIG_XZG_ZIGBEE_QUEUE_LEN), dispatch
esp_err_t zb_core_post(const zb_evt_t *e) { (void)e; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t xzg_zigbee_start(const xzg_zigbee_config_t *cfg) { (void)cfg; return ESP_ERR_NOT_SUPPORTED; }
cJSON *xzg_zigbee_status_json(void)
{
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "state", "down");
    return j;
}
