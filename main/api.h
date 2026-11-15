#ifndef API_H_
#define API_H_

#include "utils/common.h"
#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include <sys/param.h>
#include <sys/unistd.h>
#include <sys/stat.h>
#include <sys/queue.h>
#include <dirent.h>

#include <freertos/semphr.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_vfs.h"
#include "esp_littlefs.h"
#include "esp_http_server.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include "esp_app_format.h"

#include "cJSON.h"
#include "api.h"
// #include <led_strip.h>
#include <lwip/ip_addr.h>
// #include "../settings.h"
#include "esp_flash.h"
#include "esp_spi_flash.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"

#include "const/keys.h"
#include "config.h"
#include "utils/network.h"
#include "utils/common.h"
#include "utils/fs.h"
#include "webserver.h"
#include "wifi.h"
#include "eth.h"

esp_err_t
api_init(httpd_handle_t server);
esp_err_t cors_handler(httpd_req_t *req);

enum API_PAGE_t
{
    API_PAGE_ROOT,
    API_PAGE_GENERAL,
    API_PAGE_NETWORK,
    API_PAGE_UARTS,
    API_PAGE_SECURITY,
    API_PAGE_TOOLS,
    API_PAGE_ABOUT,
    API_PAGE_MQTT,
    API_PAGE_VPN,

};

// void send_sse_message(const char *event, const char *message);

// void sendEvents(void *pvParameters);

#endif /* API_H_ */
