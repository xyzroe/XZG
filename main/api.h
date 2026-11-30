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
#include "esp_private/esp_clk.h"
#include "esp_flash.h"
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
#include "board.h"
#include "ota.h"
#include "events.h"
#include "per.h"
#include "chip.h"
#include "radio_info.h"
#include "wsbridge.h"
#include "mtproxy.h"
#include "mtproxy.h" // keep single include; globals come from config.h/api.h
#include "zb_ctl.h"
#include "timesync.h"
#include "uarts.h"
#include "netlog.h"
#include "nvs_flash.h"
#include "esp_timer.h"
#include <dirent.h>
#include <ctype.h>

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
    API_PAGE_HARDWARE,
    API_PAGE_LOGS, // 10: network log sinks (netlog.c)
    API_PAGE_MT,   // 11: XZG-MT tools in an iframe (/mt/ proxy), static page
    API_PAGE_BLE,  // 12: BLE proxy (ble_proxy_glue.c)
};

enum API_ACTION_t
{
    API_GET_PAGE,
    API_GET_PARAM,
    API_STARTWIFISCAN,
    API_WIFISCANSTATUS,
    API_RESERVED_4, // was the file list (now /fs/*), numbers must stay stable
    API_RESERVED_5,
    API_SEND_HEX,
    API_WIFICONNECTSTAT,
    API_CMD,
    API_GET_LOG,
    API_RESERVED_10,
};

// Must match `commands` in websrc/js/functions.js
enum API_CMD_t
{
    CMD_ZB_ROUTER_RECON = 0,
    CMD_ZB_RST = 1,
    CMD_ZB_BSL = 2,
    CMD_ESP_RES = 3,
    CMD_ADAP_LAN = 4,
    CMD_ADAP_USB = 5,
    CMD_LED_ACT = 6,
    CMD_ESP_FAC_RES = 13,
    CMD_BRD_NAME = 16,
    CMD_HW_DETECT = 17,
    CMD_UART_BAUD = 18, // &uart=1&baud=115200: runtime change, persisted when baud % 9600 == 0
    CMD_UART_ROLE = 19, // &uart=1&role=0|1|2 (raw / Z-Stack / EZSP), persisted
    CMD_UART_PIN = 20,  // &uart=1&pin=rst|bsl&level=0|1: manual control line level, runtime only
};

// void send_sse_message(const char *event, const char *message);

// void sendEvents(void *pvParameters);

void schedule_restart(void); // reboot ~1 s later, after the HTTP response is out

#endif /* API_H_ */
