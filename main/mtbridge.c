// XZG-MT bridge emulation (standalone mode).
// The gateway serves the same API the Go bridge does, so the MT multi-tool
// treats the gateway itself as the "bridge with local serial ports":
//   /mdns  - device list: /dev/uart1 (port 6638), /dev/uart2 (6639)
//   /connect - WebSocket <-> UART byte pipe (wsbridge.c, shared state)
//   /sc    - DTR(RST)/RTS(BSL)... see MT: dtr=BSL line, rts=RESET line + baud
//   /gpio  - raw pin set for /gl-exported paths
//   /gl    - exported control pin list for MT BSL/RST templates
// Plain http only, no TLS anywhere (per project decision).
#include "access.h"
#include "mtbridge.h"

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "lwip/inet.h"
#include "driver/gpio.h"
#include "cJSON.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "uarts.h"
#include "zb_ctl.h"
#include "wsbridge.h"

#define MT_PORT 8765
#define MT_CTRL_PORT 32769

static const char *TAG = "mtbridge";

extern SysVarsStruct vars;
extern ThisConfigStruct hwConfig;
extern NetworkConfigStruct networkCfg;
extern SystemConfigStruct systemCfg;

static void cors(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET,POST,OPTIONS");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type,Accept,Origin,X-Requested-With,Authorization");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Private-Network", "true");
}

static void ip_str(char *out, size_t n)
{
    out[0] = 0;
    const char *ifkeys[] = {"WIFI_STA_DEF", "ETH_DEF"};
    for (size_t i = 0; i < sizeof(ifkeys) / sizeof(ifkeys[0]); i++)
    {
        esp_netif_t *netif = esp_netif_get_handle_from_ifkey(ifkeys[i]);
        if (!netif)
        {
            continue;
        }
        esp_netif_ip_info_t info;
        if (esp_netif_get_ip_info(netif, &info) == ESP_OK && info.ip.addr)
        {
            snprintf(out, n, IPSTR, IP2STR(&info.ip));
            return;
        }
    }
}

static cJSON *add_uart_device(cJSON *devs, const char *name, const char *ip, int port)
{
    cJSON *d = cJSON_CreateObject();
    cJSON_AddItemToArray(devs, d);
    cJSON_AddStringToObject(d, "name", name);
    cJSON_AddStringToObject(d, "host", ip);
    cJSON_AddNumberToObject(d, "port", port);
    cJSON_AddStringToObject(d, "type", "local");
    cJSON_AddStringToObject(d, "protocol", "serial");
    char fqdn[80];
    snprintf(fqdn, sizeof(fqdn), "%s.local", systemCfg.deviceId);
    cJSON_AddStringToObject(d, "fqdn", fqdn);
    cJSON *txt = cJSON_AddObjectToObject(d, "txt");
    cJSON_AddStringToObject(txt, "board", hwConfig.board);
    cJSON_AddStringToObject(txt, "serial_number", systemCfg.deviceId);
    return d;
}

char *mtbridge_mdns_json(void)
{
    char ip[16];
    ip_str(ip, sizeof(ip));
    cJSON *root = cJSON_CreateObject();
    cJSON *devs = cJSON_AddArrayToObject(root, "devices");
    add_uart_device(devs, "/dev/uart1", ip, 6638);
#if SOC_UART_HP_NUM > 2
    if (hwConfig.uart2.uartLink != OFF && hwConfig.uart2.txPin != GPIO_NUM_NC)
    {
        add_uart_device(devs, "/dev/uart2", ip, 6639);
    }
#endif
    char *str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return str;
}

int mtbridge_port_idx(int port) { return port == 6639 ? 1 : 0; }

// optional ?port=<6638|6639> of a request -> uart idx (default uart1)
static int req_idx(const char *qp)
{
    char pv[16] = {0};
    return qp && httpd_query_key_value(qp, "port", pv, sizeof(pv)) == ESP_OK ? mtbridge_port_idx(atoi(pv)) : 0;
}

static esp_err_t send_json_str(httpd_req_t *req, char *str)
{
    httpd_resp_set_type(req, "application/json");
    esp_err_t ret = httpd_resp_sendstr(req, str ? str : "{}");
    free(str);
    return ret;
}

static esp_err_t mdns_handler(httpd_req_t *req)
{
    cors(req);
    return send_json_str(req, mtbridge_mdns_json());
}

// GET /sc?port=<6638|6639>[&dtr=0|1][&rts=0|1][&baud=N]
// MT semantics: dtr = BSL (flash) line, rts = RESET line, levels are logical
// (1 = function asserted). Physical polarity comes from the board boot sequences.
static esp_err_t sc_handler(httpd_req_t *req)
{
    cors(req);
    char qp[160] = {0};
    char pv[16] = {0};
    int has_rst = 0, rst_lvl = 0, has_bsl = 0, bsl_lvl = 0, baud = 0;
    bool has_qp = httpd_req_get_url_query_str(req, qp, sizeof(qp)) == ESP_OK;
    int idx = req_idx(has_qp ? qp : NULL);
    if (has_qp)
    {
        if (httpd_query_key_value(qp, "dtr", pv, sizeof(pv)) == ESP_OK)
        {
            has_bsl = 1;
            bsl_lvl = atoi(pv) != 0;
        }
        if (httpd_query_key_value(qp, "rts", pv, sizeof(pv)) == ESP_OK)
        {
            has_rst = 1;
            rst_lvl = atoi(pv) != 0;
        }
        if (httpd_query_key_value(qp, "baud", pv, sizeof(pv)) == ESP_OK)
        {
            baud = atoi(pv);
        }
    }
    if (!has_rst && !has_bsl && baud <= 0)
    {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json_str(req, strdup("{\"error\":\"Missing dtr/rts/baud param\"}"));
    }

    // logical -> physical: asserted = active level from board sequences
    zb_ctl_set_lines(idx, has_rst, rst_lvl, has_bsl, bsl_lvl);

    bool baud_ok = true;
    if (baud > 0)
    {
        baud_ok = uarts_set_baud(idx, baud);
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", baud_ok);
    if (has_rst) { cJSON_AddNumberToObject(root, "rts", rst_lvl); }
    if (has_bsl) { cJSON_AddNumberToObject(root, "dtr", bsl_lvl); }
    if (baud > 0) { cJSON_AddNumberToObject(root, "baud", baud); }
    char *str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return send_json_str(req, str);
}

// GET /gl[?port=6639] -> control pins of uart1 (or of the port's uart) for MT BSL/RST template selects. MT's "Local Serial via Bridge" preset
// auto-selects the entries labelled exactly "zb:boot" / "zb:reset"; value is logical (1 = asserted).
static void gl_add(cJSON *arr, const char *path, const char *label, int lvl, int act)
{
    cJSON *e = cJSON_CreateObject();
    cJSON_AddItemToArray(arr, e);
    cJSON_AddStringToObject(e, "path", path);
    cJSON_AddStringToObject(e, "label", label);
    cJSON_AddStringToObject(e, "value", lvl == act ? "1" : "0");
}

static esp_err_t gl_handler(httpd_req_t *req)
{
    cors(req);
    char qp[48] = {0};
    int idx = req_idx(httpd_req_get_url_query_str(req, qp, sizeof(qp)) == ESP_OK ? qp : NULL);
    int rp = -1, bp = -1, ra = 0, ba = 0, rl = 1, bl = 1;
    zb_ctl_pin_info(idx, &rp, &bp, &ra, &ba);
    zb_ctl_level_info(idx, &rl, &bl);
    cJSON *root = cJSON_CreateObject();
    cJSON *gpio = cJSON_AddArrayToObject(root, "gpio");
    if (rp >= 0) { gl_add(gpio, "rst", "zb:reset", rl, ra); }
    if (bp >= 0) { gl_add(gpio, "bsl", "zb:boot", bl, ba); }
    char *str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return send_json_str(req, str);
}

// GET /gpio?path=rst|bsl&set=0|1[&port=6639] -> logical line level (1 = asserted), like an active-low sysfs GPIO
// in the Go bridge; this is what MT drives when zb:boot / zb:reset are selected
static esp_err_t gpio_handler(httpd_req_t *req)
{
    cors(req);
    char qp[96] = {0};
    char pv[32] = {0};
    char path[16] = {0};
    int set = -1;
    bool has_qp = httpd_req_get_url_query_str(req, qp, sizeof(qp)) == ESP_OK;
    int idx = req_idx(has_qp ? qp : NULL);
    if (has_qp)
    {
        if (httpd_query_key_value(qp, "path", pv, sizeof(pv)) == ESP_OK)
        {
            strlcpy(path, pv, sizeof(path));
        }
        if (httpd_query_key_value(qp, "set", pv, sizeof(pv)) == ESP_OK)
        {
            set = atoi(pv) != 0;
        }
    }
    int rp = -1, bp = -1;
    zb_ctl_pin_info(idx, &rp, &bp, NULL, NULL);
    bool is_rst = strcmp(path, "rst") == 0, is_bsl = strcmp(path, "bsl") == 0;
    if (((!is_rst || rp < 0) && (!is_bsl || bp < 0)) || set < 0)
    {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json_str(req, strdup("{\"error\":\"Unknown path or missing set\"}"));
    }
    zb_ctl_set_lines(idx, is_rst, set, is_bsl, set);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    char *str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return send_json_str(req, str);
}

void mtbridge_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = MT_PORT;
    cfg.ctrl_port = MT_CTRL_PORT;
    cfg.max_open_sockets = 4;
    httpd_handle_t server = NULL;
    if (httpd_start(&server, &cfg) != ESP_OK)
    {
        ESP_LOGE(TAG, "httpd on :%d failed", MT_PORT);
        return;
    }
    static const httpd_uri_t uris[] = {
        {.uri = "/mdns", .method = HTTP_GET, .handler = mdns_handler},
        {.uri = "/sc", .method = HTTP_GET, .handler = sc_handler},
        {.uri = "/gl", .method = HTTP_GET, .handler = gl_handler},
        {.uri = "/gpio", .method = HTTP_GET, .handler = gpio_handler},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++)
    {
        if (access_register(server, &uris[i]) != ESP_OK)
        {
            ESP_LOGE(TAG, "register %s failed", uris[i].uri);
        }
    }
    wsbridge_register(server);
    ESP_LOGI(TAG, "MT bridge API on :%d", MT_PORT);
}
