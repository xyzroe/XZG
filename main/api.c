#include "api.h"
#include "wg.h"
#include "backup.h"
#include "partmgr.h"
#include "driver/gpio.h"

static const char *TAG_web = "WEB_SERVER";

/* Max length a file path can have on storage */
#define FILE_PATH_MAX (ESP_VFS_PATH_MAX + CONFIG_SPIFFS_OBJ_NAME_LEN)
#define IS_FILE_EXT(filename, ext) \
    (strlen(filename) >= strlen(ext) && strcasecmp(&filename[strlen(filename) - strlen(ext)], ext) == 0)

#define BUFFSIZE 1024
#define MAX_POST_SIZE 4096
static char ota_write_data[BUFFSIZE + 1] = {0};
/* Max size of an individual file. Make sure this
 * value is same as that set in upload_script.html */
#define MAX_FILE_SIZE (200 * 1024) // 200 KB
#define MAX_FILE_SIZE_STR "200KB"
/* Scratch buffer size */
#define SCRATCH_BUFSIZE 8192
struct file_server_data
{
    /* Base path of file storage */
    char base_path[ESP_VFS_PATH_MAX + 1];
    /* Scratch buffer for temporary storage during file transfer */
    char scratch[SCRATCH_BUFSIZE];
};

// Define a structure for URI-to-filepath mapping
typedef struct
{
    const char *uri;
    const char *filepath;
} uri_filepath_map_t;

// Обновляем структуру клиента

// Initialize the mapping

/*

    serverWeb.on("/lg/zh.json", []()
                 { sendGzipFromFS("/json/zh.json.gz", contTypeJson); });
    serverWeb.on("/lg/es.json", []()
                 { sendGzipFromFS("/json/es.json.gz", contTypeJson); });
    serverWeb.on("/lg/pt.json", []()
                 { sendGzipFromFS("/json/pt.json.gz", contTypeJson); });
    serverWeb.on("/lg/ru.json", []()
                 { sendGzipFromFS("/json/ru.json.gz", contTypeJson); });
    serverWeb.on("/lg/fr.json", []()
                 { sendGzipFromFS("/json/fr.json.gz", contTypeJson); });
    serverWeb.on("/lg/de.json", []()
                 { sendGzipFromFS("/json/de.json.gz", contTypeJson); });
    serverWeb.on("/lg/ja.json", []()
                 { sendGzipFromFS("/json/ja.json.gz", contTypeJson); });
    serverWeb.on("/lg/tr.json", []()
                 { sendGzipFromFS("/json/tr.json.gz", contTypeJson); });
    serverWeb.on("/lg/it.json", []()
                 { sendGzipFromFS("/json/it.json.gz", contTypeJson); });
    serverWeb.on("/lg/pl.json", []()
                 { sendGzipFromFS("/json/pl.json.gz", contTypeJson); });
    serverWeb.on("/lg/cz.json", []()
                 { sendGzipFromFS("/json/cz.json.gz", contTypeJson); })

*/
static const uri_filepath_map_t uri_filepath_map[] = {
    // Images files
    /*{"/logo.svg", "/img/logo.svg"},
    {"/icons.svg", "/img/icons.svg"},*/
    // Language files
    /*{"/lg/en.json", "/json/en.json"},
    {"/lg/de.json", "/json/de.json"},
    {"/lg/uk.json", "/json/uk.json"},
    {"/lg/ru.json", "/json/ru.json"},
    {"/lg/zh.json", "/json/zh.json"},
    {"/lg/es.json", "/json/es.json"},
    {"/lg/pt.json", "/json/pt.json"},
    {"/lg/fr.json", "/json/fr.json"},
    {"/lg/ja.json", "/json/ja.json"},
    {"/lg/tr.json", "/json/tr.json"},
    {"/lg/it.json", "/json/it.json"},
    {"/lg/pl.json", "/json/pl.json"},
    {"/lg/cz.json", "/json/cz.json"},

    {"/js/i18nextHttpBackend.min.js", "/js/i18nextHttp.min.js"}*/
};

extern SysVarsStruct vars;
extern SystemConfigStruct systemCfg;
extern NetworkConfigStruct networkCfg;
extern VpnConfigStruct vpnCfg;
extern MqttConfigStruct mqttCfg;
extern LogConfigStruct logCfg;
extern ThisConfigStruct hwConfig;

// In-place decode of application/x-www-form-urlencoded strings
static void url_decode(char *s)
{
    char *o = s;
    for (; *s; s++, o++)
    {
        if (*s == '+')
        {
            *o = ' ';
        }
        else if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2]))
        {
            char hex[3] = {s[1], s[2], 0};
            *o = (char)strtol(hex, NULL, 16);
            s += 2;
        }
        else
        {
            *o = *s;
        }
    }
    *o = '\0';
}

// Function to get the mapped filepath for a given URI
static const char *get_mapped_filepath(const char *uri)
{
    const size_t map_len = sizeof(uri_filepath_map) / sizeof(uri_filepath_map[0]);
    for (size_t i = 0; i < map_len; ++i)
    {
        if (strcmp(uri, uri_filepath_map[i].uri) == 0)
        {
            return uri_filepath_map[i].filepath;
        }
    }
    return NULL;
}

static esp_err_t set_content_type_from_file(httpd_req_t *req, const char *filename)
{
    static const struct
    {
        const char *ext;
        const char *type;
    } content_types[] = {
        {".pdf", "application/pdf"},
        {".html", "text/html"},
        {".htm", "text/html"},
        {".css", "text/css"},
        {".js", "application/javascript"},
        {".json", "application/json"},
        {".txt", "text/plain"},
        {".jpg", "image/jpeg"},
        {".jpeg", "image/jpeg"},
        {".png", "image/png"},
        {".gif", "image/gif"},
        {".ico", "image/x-icon"},
        {".xml", "text/xml"},
        {".zip", "application/x-zip"},
        {".svg", "image/svg+xml"},
    };

    ESP_LOGD(TAG_web, "filename: %s", filename);

    bool is_gz = IS_FILE_EXT(filename, ".gz");
    char *base_filename = NULL;
    if (is_gz)
    {
        base_filename = strndup(filename, strlen(filename) - 3);
        if (!base_filename)
        {
            ESP_LOGE(TAG_web, "Failed to allocate memory for base filename");
            return ESP_ERR_NO_MEM;
        }
        filename = base_filename;
    }

    for (size_t i = 0; i < sizeof(content_types) / sizeof(content_types[0]); ++i)
    {
        if (IS_FILE_EXT(filename, content_types[i].ext))
        {
            httpd_resp_set_type(req, content_types[i].type);
            if (is_gz)
            {
                free(base_filename);
                return httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
            }
            free(base_filename);
            return ESP_OK;
        }
    }

    httpd_resp_set_type(req, "text/plain");
    if (is_gz)
    {
        free(base_filename);
        return httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    }
    free(base_filename);
    return ESP_OK;
}

static const char *get_path_from_uri(char *dest, const char *base_path, const char *uri, size_t destsize)
{
    const size_t base_pathlen = strlen(base_path);
    size_t pathlen = strlen(uri);

    const char *quest = strchr(uri, '?');
    if (quest)
    {
        pathlen = MIN(pathlen, quest - uri);
    }
    const char *hash = strchr(uri, '#');
    if (hash)
    {
        pathlen = MIN(pathlen, hash - uri);
    }

    if (base_pathlen + pathlen + 1 > destsize)
    {
        return NULL;
    }

    strcpy(dest, base_path);
    strlcpy(dest + base_pathlen, uri, pathlen + 1);

    return dest + base_pathlen;
}

// Function to check if a path is a directory
static bool is_directory(const char *path)
{
    return path[strlen(path) - 1] == '/';
}

// Function to check if a path has an extension
static bool has_extension(const char *path)
{
    const char *dot = strrchr(path, '.');
    return dot != NULL;
}

static esp_err_t send_file(httpd_req_t *req, const char *filepath)
{
    // ESP_LOGI(TAG_web, "Opening file: %s", filepath);
    FILE *fd = fopen(filepath, "r");
    if (!fd)
    {
        ESP_LOGE(TAG_web, "Failed to open file: %s", filepath);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to open file");
        return ESP_FAIL;
    }

    struct stat file_stat;
    if (stat(filepath, &file_stat) == -1)
    {
        ESP_LOGE(TAG_web, "Failed to stat file: %s", filepath);
        fclose(fd);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to stat file");
        return ESP_FAIL;
    }

    set_content_type_from_file(req, filepath);

    struct file_server_data *server_data = (struct file_server_data *)req->user_ctx;
    if (!server_data)
    {
        ESP_LOGE(TAG_web, "Server data is NULL");
        fclose(fd);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Server data is NULL");
        return ESP_FAIL;
    }

    char *chunk = server_data->scratch;
    if (!chunk)
    {
        ESP_LOGE(TAG_web, "Scratch buffer is NULL");
        fclose(fd);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Scratch buffer is NULL");
        return ESP_FAIL;
    }

    size_t chunksize;
    do
    {
        chunksize = fread(chunk, 1, SCRATCH_BUFSIZE, fd);
        if (chunksize > 0)
        {
            if (httpd_resp_send_chunk(req, chunk, chunksize) != ESP_OK)
            {
                fclose(fd);
                ESP_LOGE(TAG_web, "File sending failed!");
                httpd_resp_sendstr_chunk(req, NULL);
                httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to send file");
                return ESP_FAIL;
            }
        }
    } while (chunksize > 0);

    fclose(fd);
    httpd_resp_send_chunk(req, NULL, 0);
    // ESP_LOGI(TAG_web, "File sending complete: %s", filepath);
    return ESP_OK;
}

////////////////////////////////////////////////////////////////////////////////
static esp_err_t download_get_handler(httpd_req_t *req)
{

    ESP_LOGD(TAG_web, "File GET %s", req->uri);

    // cors_handler(req);
    char filepath[FILE_PATH_MAX];
    struct stat file_stat;

    // Determine the file path
    const char *uri = req->uri;
    const char *mapped_filepath = get_mapped_filepath(uri);
    if (mapped_filepath)
    {
        uri = mapped_filepath;
    }

    const char *filename = get_path_from_uri(filepath, ((struct file_server_data *)req->user_ctx)->base_path,
                                             uri, sizeof(filepath));
    if (!filename)
    {
        ESP_LOGE(TAG_web, "Filename is too long");
        /* Respond with 500 Internal Server Error */
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Filename too long");
        return ESP_FAIL;
    }

    // Check if the path is a directory or does not have an extension
    if (!mapped_filepath && (is_directory(req->uri) || !has_extension(req->uri)))
    {
        strlcpy(filepath, "/fs_data/html/loader.html", sizeof(filepath));
    }

    char *file_status = "";

    if (stat(filepath, &file_stat) == -1)
    {
        file_status = "not found";
        strcat(filepath, ".gz");
        if (stat(filepath, &file_stat) == -1)
        {
            /* Respond with 404 Not Found */
            // ESP_LOGW(TAG_web, "Req file: %s = %s", filepath, file_status);
            httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "File does not exist");
            return ESP_FAIL;
        }
        else
        {
            file_status = "(fix)";
        }
    }

    // ESP_LOGI(TAG_web, "Send file: %s %s (%ld bytes)", filepath, file_status, file_stat.st_size);
    return send_file(req, filepath);
}

static httpd_uri_t file_download = {
    .uri = "/*", // Match all URIs of type /path/to/file
    .method = HTTP_GET,
    .handler = download_get_handler,
    .user_ctx = NULL};

esp_err_t cors_handler(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type, Authorization");

    if (req->method == HTTP_OPTIONS)
    {
        char *resp = HTTPD_200;
        httpd_resp_send(req, resp, strlen(resp));
        return ESP_OK;
    }

    return ESP_OK;
}

httpd_uri_t cors_options_uri = {
    .uri = "/*",
    .method = HTTP_OPTIONS,
    .handler = cors_handler};

cJSON *getRootData(bool update_only)
{

    const char *noConn = "noConn";

    cJSON *json = cJSON_CreateObject();
    if (!update_only)
    {
        cJSON_AddStringToObject(json, "hwRev", hwConfig.board);
        // Получение информации о чипе
        const char *chip_model = get_chip_model();
        cJSON_AddStringToObject(json, "espModel", chip_model);

        // Получение информации о чипе
        esp_chip_info_t chip_info;
        esp_chip_info(&chip_info);

        cJSON_AddNumberToObject(json, "espCores", chip_info.cores);

        cJSON_AddNumberToObject(json, "espFreq", esp_clk_cpu_freq() / 1000000);

        // Получение информации о флеш-памяти
        uint32_t flash_size;
        esp_flash_get_size(NULL, &flash_size);
        cJSON_AddNumberToObject(json, "espFlashSize", flash_size / (1024 * 1024)); // Преобразование в мегабайты

        const char *flash_type = "espFlashType";
        if (chip_info.features & CHIP_FEATURE_EMB_FLASH)
        {
            cJSON_AddNumberToObject(json, flash_type, 1);
        }
        else
        {
            cJSON_AddNumberToObject(json, flash_type, 2);
        }
    }
    // Ethernet variables
    if (networkCfg.ethEnable)
    {
        cJSON_AddNumberToObject(json, ethEnblKey, networkCfg.ethEnable);
        cJSON_AddStringToObject(json, "ethMac", vars.ethMac);
        cJSON_AddNumberToObject(json, "ethConn", vars.connectedEther ? 1 : 0); // to-do remove
        cJSON_AddNumberToObject(json, "ethSpd", vars.ethSpeed);

        cJSON_AddNumberToObject(json, ethDhcpKey, networkCfg.ethDhcp ? 1 : 0);

        if (vars.connectedEther)
        {
            cJSON_AddStringToObject(json, ethIpKey, getEthIpAddress());
            cJSON_AddStringToObject(json, ethMaskKey, getEthSubnetMask());
            cJSON_AddStringToObject(json, ethGateKey, getEthGateway());
            cJSON_AddStringToObject(json, ethDns1Key, getEthDns1());
            cJSON_AddStringToObject(json, ethDns2Key, getEthDns2());
            cJSON_AddStringToObject(json, "ethIPv6", getEthIPv6Address());
        }
        else
        {
            cJSON_AddStringToObject(json, ethIpKey, networkCfg.ethDhcp ? noConn : getEthIpAddress());
            cJSON_AddStringToObject(json, ethMaskKey, networkCfg.ethDhcp ? noConn : getEthSubnetMask());
            cJSON_AddStringToObject(json, ethGateKey, networkCfg.ethDhcp ? noConn : getEthGateway());
            cJSON_AddStringToObject(json, ethDns1Key, networkCfg.ethDhcp ? noConn : getEthDns1());
            cJSON_AddStringToObject(json, ethDns2Key, networkCfg.ethDhcp ? noConn : getEthDns2());
            cJSON_AddStringToObject(json, "ethIPv6", noConn);
        }
    }

    // WiFi variables
    if (networkCfg.wifiEnable)
    {

        cJSON_AddNumberToObject(json, wifiEnblKey, networkCfg.wifiEnable);
        cJSON_AddStringToObject(json, "wifiMac", vars.wifiMac);
        cJSON_AddNumberToObject(json, "wifiConn", vars.connectedWifi ? 1 : 0);
        cJSON_AddNumberToObject(json, wifiModeKey, 1);

        cJSON_AddNumberToObject(json, "wifiDhcp", networkCfg.wifiDhcp ? 1 : 0);

        cJSON_AddStringToObject(json, wifiSsidKey, networkCfg.wifiSsid);

        if (vars.connectedWifi)
        {
            cJSON_AddNumberToObject(json, "wifiRssi", wifi_get_rssi());

            cJSON_AddStringToObject(json, wifiIpKey, getWifiIpAddress());
            cJSON_AddStringToObject(json, wifiMaskKey, getWifiSubnetMask());
            cJSON_AddStringToObject(json, wifiGateKey, getWifiGateway());
            cJSON_AddStringToObject(json, wifiDns1Key, getWifiDns1());
            cJSON_AddStringToObject(json, "wifiIPv6", getWifiIPv6Address());
        }
        else
        {
            cJSON_AddStringToObject(json, "wifiRssi", noConn);

            cJSON_AddStringToObject(json, wifiIpKey, networkCfg.wifiDhcp ? noConn : getWifiIpAddress());
            cJSON_AddStringToObject(json, wifiMaskKey, networkCfg.wifiDhcp ? noConn : getWifiSubnetMask());
            cJSON_AddStringToObject(json, wifiGateKey, networkCfg.wifiDhcp ? noConn : getWifiGateway());
            cJSON_AddStringToObject(json, wifiDns1Key, networkCfg.wifiDhcp ? noConn : getWifiDns1());
            cJSON_AddStringToObject(json, "wifiIPv6", noConn);
        }
    }

    //;

    // Добавляем uptime и температуру чипа
    cJSON_AddNumberToObject(json, "uptime", esp_timer_get_time() / 1000);

    char temp_str[10];
    float chip_c;
    if (chip_temperature(&chip_c))
    {
        snprintf(temp_str, sizeof(temp_str), "%.1f", chip_c + (int8_t)hwConfig.tempOffset);
        cJSON_AddStringToObject(json, "deviceTemp", temp_str);
    }

    cJSON_AddNumberToObject(json, "espCpu", chip_cpu_load());

    // Получение информации о heap
    int heapSize = heap_caps_get_total_size(MALLOC_CAP_DEFAULT) / 1024; // Преобразование в килобайты
    int heapFree = esp_get_free_heap_size() / 1024;                     // Преобразование в килобайты
    int heapUsed = heapSize - heapFree;

    cJSON_AddNumberToObject(json, "espHeapSize", heapSize);
    cJSON_AddNumberToObject(json, "espHeapUsed", heapUsed);

    // Получение информации о файловой системе
    unsigned int totalFs = 0;
    unsigned int usedFs = 0;
    get_fs_info(&totalFs, &usedFs);
    cJSON_AddNumberToObject(json, "espFsSize", totalFs);
    cJSON_AddNumberToObject(json, "espFsUsed", usedFs);

    int total, used;
    getNvsStats(&total, &used);

    cJSON_AddNumberToObject(json, "espNvsSize", total);
    cJSON_AddNumberToObject(json, "espNvsUsed", used);

    char lt[32];
    timesync_local_str(lt, sizeof(lt));
    cJSON_AddStringToObject(json, "localTime", lt);
    if (vars.hwLedPwrIs)
        cJSON_AddNumberToObject(json, "ledPwrOn", per_led_on(POWER_LED));
    if (vars.hwLedUsbIs)
        cJSON_AddNumberToObject(json, "ledModeOn", per_led_on(MODE_LED));
    cJSON_AddNumberToObject(json, "nightActive", per_night_active());
    {
        uart_stats_t st;
        char kb[16];
        cJSON_AddNumberToObject(json, "connectedSocketStatus", uarts_clients());
        cJSON_AddNumberToObject(json, "flashMode", uarts_flash_mode() ? 1 : 0);
        for (int i = 0; i < 2; i++)
        {
            if (!uarts_stats(i, &st))
                continue;
            char key[12];
            snprintf(key, sizeof(key), "u%dcln", i + 1);
            cJSON_AddNumberToObject(json, key, st.clients);
            snprintf(key, sizeof(key), "u%dtime", i + 1);
            cJSON_AddNumberToObject(json, key, st.connect_ms);
            snprintf(key, sizeof(key), "u%dtx", i + 1);
            snprintf(kb, sizeof(kb), "%.1f", st.tx_bytes / 1024.0);
            cJSON_AddStringToObject(json, key, kb);
            snprintf(key, sizeof(key), "u%drx", i + 1);
            snprintf(kb, sizeof(kb), "%.1f", st.rx_bytes / 1024.0);
            cJSON_AddStringToObject(json, key, kb);
            if (i == 0)
                cJSON_AddNumberToObject(json, "connectedSocket", st.connect_ms);
            int rp = -1, bp = -1, rl = 1, bl = 1;
            zb_ctl_pin_info(i, &rp, &bp, NULL, NULL);
            zb_ctl_level_info(i, &rl, &bl);
            snprintf(key, sizeof(key), "u%drstLvl", i + 1);
            if (rp >= 0)
                cJSON_AddNumberToObject(json, key, rl);
            snprintf(key, sizeof(key), "u%dbslLvl", i + 1);
            if (bp >= 0)
                cJSON_AddNumberToObject(json, key, bl);
            snprintf(key, sizeof(key), "u%dpinBusy", i + 1);
            cJSON_AddNumberToObject(json, key, zb_ctl_is_busy(i) || uarts_flash_mode());
        }
    }
    cJSON_AddStringToObject(json, "VERSION", VERSION);
    cJSON_AddStringToObject(json, "deviceId", vars.deviceId);
    cJSON_AddStringToObject(json, "idfVersion", esp_get_idf_version());
    cJSON_AddStringToObject(json, hostnameKey, networkCfg.hostname); // page title suffix
    cJSON_AddBoolToObject(json, "mqConnect", vars.mqttConn);
    cJSON_AddStringToObject(json, "mqBroker", mqttCfg.enable ? mqttCfg.server : "-");
    mqtt_stats_t mq;
    mqtt_stats(&mq);
    cJSON_AddNumberToObject(json, "mqConnectTime", mq.connected_ms); // uptime ms of the connect, 0 = offline
    cJSON_AddNumberToObject(json, "mqPublished", mq.published);
    cJSON_AddNumberToObject(json, "mqReceived", mq.received);
    if (vpnCfg.wgEnable)
    {
        wg_stats_t wg;
        wg_stats(&wg);
        cJSON_AddNumberToObject(json, "wgInit", wg.up);
        cJSON_AddNumberToObject(json, "wgConnect", wg.connected);
        cJSON_AddStringToObject(json, "wgDeviceAddr", ip4addr_ntoa(&vpnCfg.wgLocalIP));
        cJSON_AddStringToObject(json, "wgRemoteAddr", vpnCfg.wgEndAddr);
    }
    cJSON_AddNumberToObject(json, "hwStatus", hwConfig.status);
    if (vars.oneWireIs)
    {
        snprintf(temp_str, sizeof(temp_str), "%.1f", vars.temp1w);
        cJSON_AddStringToObject(json, "1wTemp", temp_str);
    }

    return json;
}

static esp_err_t send_json(httpd_req_t *req, cJSON *json)
{
    char *str = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!str)
    {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_sendstr(req, str);
    free(str);
    return err;
}

static void restart_cb(void *arg)
{
    esp_restart();
}

// Restart shortly after the HTTP response has been sent
void schedule_restart(void)
{
    static esp_timer_handle_t t = NULL;
    const esp_timer_create_args_t args = {.callback = restart_cb, .name = "api_restart"};
    if (t || esp_timer_create(&args, &t) == ESP_OK)
    {
        esp_timer_start_once(t, 1000 * 1000);
    }
}

// ---------- Hardware (flat keys = element ids of hardware.html) ----------

static cJSON *hw_to_flat(const ThisConfigStruct *c)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "boardName", c->board);
    cJSON_AddStringToObject(o, "boardVendor", c->vendor);
    cJSON_AddStringToObject(o, "boardLogo", c->logo);
    cJSON_AddStringToObject(o, "boardCss", c->css);
    cJSON_AddNumberToObject(o, "hwStatus", c->status);
    cJSON_AddStringToObject(o, "ethPhy", board_phy_name(c->eth.phyType));
    cJSON_AddNumberToObject(o, "ethAddr", c->eth.addr);
    cJSON_AddStringToObject(o, "ethClk", board_clk_name(c->eth.clkMode));
    cJSON_AddNumberToObject(o, "ethMdc", c->eth.mdcPin);
    cJSON_AddNumberToObject(o, "ethMdio", c->eth.mdiPin);
    cJSON_AddNumberToObject(o, "ethPwr", c->eth.pwrPin);
    cJSON_AddNumberToObject(o, "mistBtn", c->mist.btnPin);
    cJSON_AddNumberToObject(o, "mistBtnPlr", c->mist.btnPlr);
    cJSON_AddNumberToObject(o, "mistLedPwr", c->mist.ledPwrPin);
    cJSON_AddNumberToObject(o, "mistLedPwrPlr", c->mist.ledPwrPlr);
    cJSON_AddNumberToObject(o, "mistLedMode", c->mist.ledModePin);
    cJSON_AddNumberToObject(o, "mistLedModePlr", c->mist.ledModePlr);
    cJSON_AddNumberToObject(o, "mistUartSel", c->mist.uartSelPin);
    cJSON_AddNumberToObject(o, "mistUartSelPlr", c->mist.uartSelPlr);
    cJSON_AddNumberToObject(o, "oneWire", c->mist.oneWirePin);
    const UartConfig *u[2] = {&c->uart1, &c->uart2};
    char key[16];
    for (int i = 0; i < 2; i++)
    {
        snprintf(key, sizeof(key), "%duartRx", i + 1);
        cJSON_AddNumberToObject(o, key, u[i]->rxPin);
        snprintf(key, sizeof(key), "%duartTx", i + 1);
        cJSON_AddNumberToObject(o, key, u[i]->txPin);
        snprintf(key, sizeof(key), "%duartRts", i + 1);
        cJSON_AddNumberToObject(o, key, u[i]->rtsPin);
        snprintf(key, sizeof(key), "%duartCts", i + 1);
        cJSON_AddNumberToObject(o, key, u[i]->ctsPin);
        snprintf(key, sizeof(key), "%duartRst", i + 1);
        cJSON_AddNumberToObject(o, key, u[i]->rstPin);
        snprintf(key, sizeof(key), "%duartBsl", i + 1);
        cJSON_AddNumberToObject(o, key, u[i]->bslPin);
    }
    cJSON_AddItemToObject(o, "hwCand", board_candidates());
    return o;
}

static bool form_int(const cJSON *f, const char *key, int *out)
{
    const cJSON *it = cJSON_GetObjectItem(f, key);
    if (!cJSON_IsString(it) || it->valuestring[0] == '\0')
    {
        return false;
    }
    *out = atoi(it->valuestring);
    return true;
}

#define FORM_SET(key, field)     \
    if (form_int(f, key, &v))    \
    {                            \
        field = v;               \
    }

static bool uart_cfg_on(const UartConfig *u)
{
    return u->uartLink != OFF && u->rxPin != GPIO_NUM_NC && u->txPin != GPIO_NUM_NC && GPIO_IS_VALID_GPIO(u->rxPin) &&
           GPIO_IS_VALID_OUTPUT_GPIO(u->txPin); // same test the bridge applies at start
}

static void hw_from_form(ThisConfigStruct *c, const cJSON *f)
{
    int v;
    const cJSON *it;
    if (cJSON_IsString(it = cJSON_GetObjectItem(f, "boardName")) && it->valuestring[0])
        strlcpy(c->board, it->valuestring, sizeof(c->board));
    if (cJSON_IsString(it = cJSON_GetObjectItem(f, "boardVendor")))
        strlcpy(c->vendor, it->valuestring, sizeof(c->vendor));
    if (cJSON_IsString(it = cJSON_GetObjectItem(f, "boardLogo")))
        strlcpy(c->logo, it->valuestring, sizeof(c->logo));
    if (cJSON_IsString(it = cJSON_GetObjectItem(f, "boardCss")))
        strlcpy(c->css, it->valuestring, sizeof(c->css));
    if (cJSON_IsString(it = cJSON_GetObjectItem(f, "ethPhy")))
        c->eth.phyType = board_phy_from_name(it->valuestring);
    if (cJSON_IsString(it = cJSON_GetObjectItem(f, "ethClk")))
        c->eth.clkMode = board_clk_from_name(it->valuestring);
    FORM_SET("ethAddr", c->eth.addr);
    FORM_SET("ethMdc", c->eth.mdcPin);
    FORM_SET("ethMdio", c->eth.mdiPin);
    FORM_SET("ethPwr", c->eth.pwrPin);
    FORM_SET("mistBtn", c->mist.btnPin);
    FORM_SET("mistBtnPlr", c->mist.btnPlr);
    FORM_SET("mistLedPwr", c->mist.ledPwrPin);
    FORM_SET("mistLedPwrPlr", c->mist.ledPwrPlr);
    FORM_SET("mistLedMode", c->mist.ledModePin);
    FORM_SET("mistLedModePlr", c->mist.ledModePlr);
    FORM_SET("mistUartSel", c->mist.uartSelPin);
    FORM_SET("mistUartSelPlr", c->mist.uartSelPlr);
    FORM_SET("oneWire", c->mist.oneWirePin);
    UartConfig *u[2] = {&c->uart1, &c->uart2};
    char key[16];
    for (int i = 0; i < 2; i++)
    {
        snprintf(key, sizeof(key), "%duartRx", i + 1);
        FORM_SET(key, u[i]->rxPin);
        snprintf(key, sizeof(key), "%duartTx", i + 1);
        FORM_SET(key, u[i]->txPin);
        snprintf(key, sizeof(key), "%duartRts", i + 1);
        FORM_SET(key, u[i]->rtsPin);
        snprintf(key, sizeof(key), "%duartCts", i + 1);
        FORM_SET(key, u[i]->ctsPin);
        snprintf(key, sizeof(key), "%duartRst", i + 1);
        FORM_SET(key, u[i]->rstPin);
        snprintf(key, sizeof(key), "%duartBsl", i + 1);
        FORM_SET(key, u[i]->bslPin);
        // pins decide whether the port exists: both RX/TX set -> bridge on, otherwise UART2 off
        bool pins = u[i]->rxPin != GPIO_NUM_NC && u[i]->txPin != GPIO_NUM_NC;
        if (pins && u[i]->uartLink == OFF)
            u[i]->uartLink = LAN;
        else if (!pins && i == 1)
            u[i]->uartLink = OFF;
    }
    c->status = HW_USER;
}

static cJSON *hw_state(void)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "status", hwConfig.status);
    cJSON_AddBoolToObject(o, "attention", board_needs_attention(&hwConfig));
    cJSON_AddStringToObject(o, "board", hwConfig.board);
    cJSON_AddStringToObject(o, "vendor", hwConfig.vendor);
    cJSON_AddStringToObject(o, "logo", hwConfig.logo);
    cJSON_AddStringToObject(o, "css", hwConfig.css);
    return o;
}

// ---------- Pages ----------

static esp_err_t api_page(httpd_req_t *req, int page)
{
    cJSON *json = NULL;
    switch (page)
    {
    case API_PAGE_ROOT:
        json = getRootData(false);
        break;
    case API_PAGE_GENERAL:
        json = cJSON_CreateObject();
        serializeSystemConfigToJson(&systemCfg, json);
        cJSON_AddStringToObject(json, hostnameKey, networkCfg.hostname);
        cJSON_AddStringToObject(json, timeZoneNameKey, systemCfg.timeZone);
        cJSON_AddBoolToObject(json, "hwBtnIs", vars.hwBtnIs);
        cJSON_AddBoolToObject(json, "hwLedUsbIs", vars.hwLedUsbIs);
        cJSON_AddBoolToObject(json, "hwLedPwrIs", vars.hwLedPwrIs);
        break;
    case API_PAGE_NETWORK:
        json = cJSON_CreateObject();
        serializeNetworkConfigToJson(&networkCfg, json);
        break;
    case API_PAGE_MQTT:
        json = cJSON_CreateObject();
        serializeMqttConfigToJson(&mqttCfg, json, mqttSuffixKey);
        break;
    case API_PAGE_VPN:
        json = cJSON_CreateObject();
        serializeVpnConfigToJson(&vpnCfg, json, NULL);
        break;
    case API_PAGE_HARDWARE:
        json = hw_to_flat(&hwConfig);
        break;
    case API_PAGE_LOGS:
        json = cJSON_CreateObject();
        serializeLogConfigToJson(&logCfg, json);
        break;
    case API_PAGE_UARTS:
        json = cJSON_CreateObject();
        cJSON_AddNumberToObject(json, "uart1TcpPort", hwConfig.uart1.tcpPort);
        cJSON_AddNumberToObject(json, "uart2TcpPort", hwConfig.uart2.tcpPort);
        cJSON_AddBoolToObject(json, "uart1On", uart_cfg_on(&hwConfig.uart1));
        cJSON_AddBoolToObject(json, "uart2On", uart_cfg_on(&hwConfig.uart2));
        cJSON_AddNumberToObject(json, "uart1Role", hwConfig.uart1.uartRole);
        cJSON_AddNumberToObject(json, "uart2Role", hwConfig.uart2.uartRole);
        break;
    case API_PAGE_TOOLS:
    case API_PAGE_MT:
    case API_PAGE_ABOUT:
    case API_PAGE_SECURITY:
        json = cJSON_CreateObject();
        break;
    default:
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid page");
    }
    return send_json(req, json);
}

// ---------- Files ----------

static void list_dir(const char *dir, const char *rel, cJSON *arr)
{
    DIR *d = opendir(dir);
    if (!d)
    {
        return;
    }
    struct dirent *e;
    char path[320], relPath[320];
    while ((e = readdir(d)) != NULL)
    {
        snprintf(path, sizeof(path), "%.60s/%.255s", dir, e->d_name);
        snprintf(relPath, sizeof(relPath), "%.60s/%.255s", rel, e->d_name);
        if (e->d_type == DT_DIR)
        {
            list_dir(path, relPath, arr);
            continue;
        }
        struct stat st;
        cJSON *f = cJSON_CreateObject();
        cJSON_AddStringToObject(f, "filename", relPath);
        cJSON_AddNumberToObject(f, "size", stat(path, &st) == 0 ? st.st_size : 0);
        cJSON_AddItemToArray(arr, f);
    }
    closedir(d);
}

static bool safe_fs_path(const char *name, char *out, size_t size)
{
    if (name[0] != '/' || strstr(name, ".."))
    {
        return false;
    }
    snprintf(out, size, "/fs_data%s", name);
    return true;
}

// ---------- Commands ----------

static int cmd_uart_idx(const char *query)
{
    char ub[4];
    return httpd_query_key_value(query, "uart", ub, sizeof(ub)) == ESP_OK && atoi(ub) == 2 ? 1 : 0;
}

static esp_err_t api_cmd(httpd_req_t *req, const char *query)
{
    char val[64];
    if (httpd_query_key_value(query, "cmd", val, sizeof(val)) != ESP_OK)
    {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing cmd");
    }
    switch (atoi(val))
    {
    case CMD_ESP_RES:
        httpd_resp_sendstr(req, "ok");
        schedule_restart();
        return ESP_OK;
    case CMD_ZB_RST: // optional &uart=1|2 (default 1); sequences come from the UART role (raw: none -> 409)
    case CMD_ZB_BSL:
    case CMD_ZB_ROUTER_RECON:
    {
        int idx = cmd_uart_idx(query), c = atoi(val);
        zb_seq_t seq = c == CMD_ZB_RST ? ZB_SEQ_RESET : c == CMD_ZB_BSL ? ZB_SEQ_BSL : ZB_SEQ_REJOIN;
        if (!zb_ctl_has_seq(idx, seq) || zb_ctl_is_busy(idx))
        {
            httpd_resp_set_status(req, "409 Conflict");
            return httpd_resp_sendstr(req, zb_ctl_is_busy(idx) ? "busy" : "no sequence for this role / pins");
        }
        if (seq == ZB_SEQ_BSL)
        {
            uarts_exclusive(true); // flashing begins: no new clients, MQTT paused
        }
        if (!zb_ctl_run_async(idx, seq)) // own task: the httpd worker is free at once (reset/rejoin leave flash mode)
        {
            httpd_resp_set_status(req, "409 Conflict");
            return httpd_resp_sendstr(req, "busy");
        }
        return httpd_resp_sendstr(req, "ok");
    }
    case CMD_UART_PIN: // &uart=1|2&pin=rst|bsl&level=0|1: runtime only, configured pins only
    {
        char pb[8] = "", lb[4] = "";
        int idx = cmd_uart_idx(query);
        if (httpd_query_key_value(query, "pin", pb, sizeof(pb)) != ESP_OK ||
            httpd_query_key_value(query, "level", lb, sizeof(lb)) != ESP_OK)
        {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing pin/level");
        }
        int r = zb_ctl_manual_set(idx, pb, lb[0] == '1' ? 1 : lb[0] == '0' ? 0 : -1);
        if (r == -1)
        {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad uart/pin/level");
        }
        if (r == -2)
        {
            httpd_resp_set_status(req, "409 Conflict");
            return httpd_resp_sendstr(req, "busy");
        }
        return send_json(req, zb_ctl_pin_json(idx));
    }
    case CMD_UART_ROLE: // &uart=1|2&role=0|1|2: persisted at once, the radio_info cache follows
    {
        char rb[4];
        int idx = cmd_uart_idx(query);
        if (httpd_query_key_value(query, "role", rb, sizeof(rb)) != ESP_OK || atoi(rb) < 0 ||
            atoi(rb) >= UART_ROLE_MAX)
        {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad role");
        }
        UartConfig *u = idx ? &hwConfig.uart2 : &hwConfig.uart1;
        if (u->uartRole != (uart_role_t)atoi(rb))
        {
            u->uartRole = (uart_role_t)atoi(rb);
            saveHwConfig(&hwConfig);
        }
        httpd_resp_sendstr(req, "ok");
        zb_ctl_set_role(idx, u->uartRole);
        radio_info_set_role(idx, u->uartRole);
        return ESP_OK;
    }
    case CMD_UART_BAUD:
    {
        char ub[8], bb[16];
        if (httpd_query_key_value(query, "baud", bb, sizeof(bb)) != ESP_OK)
        {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing baud");
        }
        int idx = 0; // default: UART1
        if (httpd_query_key_value(query, "uart", ub, sizeof(ub)) == ESP_OK)
        {
            idx = atoi(ub) - 1;
        }
        int baud = atoi(bb);
        if (baud < 1200 || baud > 2000000)
        {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad baud");
        }
        if (!uarts_set_baud(idx, baud))
        {
            return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "No such uart");
        }
        if (baud % 9600 == 0 && baud / 9600 <= 255)
        { // fits the 9600-multiplier config field: persist
            if (idx == 0)
            {
                hwConfig.uart1.baudRate = baud / 9600;
            }
            else if (idx == 1)
            {
                hwConfig.uart2.baudRate = baud / 9600;
            }
            saveHwConfig(&hwConfig);
        }
        else
        {
            ESP_LOGW(TAG_web, "baud %d is not a 9600 multiple: runtime only, not persisted", baud);
        }
        return httpd_resp_sendstr(req, "ok");
    }
    case CMD_ADAP_LAN:
    case CMD_ADAP_USB:
        systemCfg.workMode = atoi(val) == CMD_ADAP_USB ? 1 : 0;
        saveSystemConfig(&systemCfg);
        httpd_resp_sendstr(req, "ok");
        schedule_restart();
        return ESP_OK;
    case CMD_LED_ACT:
    {
        char led[8], act[8];
        if (httpd_query_key_value(query, "led", led, sizeof(led)) != ESP_OK ||
            httpd_query_key_value(query, "act", act, sizeof(act)) != ESP_OK ||
            atoi(led) < 0 || atoi(led) > 1 || atoi(act) < 0 || atoi(act) > LED_FLASH_3Hz)
        {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad led/act");
        }
        per_led_set((LED_t)atoi(led), (LEDMode)atoi(act));
        return httpd_resp_sendstr(req, "ok");
    }
    case CMD_ESP_FAC_RES:
        ESP_LOGW(TAG_web, "Factory reset");
        nvs_flash_erase();
        httpd_resp_sendstr(req, "ok");
        schedule_restart();
        return ESP_OK;
    case CMD_BRD_NAME:
    {
        // Apply a board from boards.json as a user choice
        char name[64];
        if (httpd_query_key_value(query, "board", name, sizeof(name)) != ESP_OK)
        {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing board");
        }
        url_decode(name);
        cJSON *root = boards_load();
        const cJSON *b = root ? boards_find(root, name) : NULL;
        if (!b)
        {
            cJSON_Delete(root);
            return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Board not found");
        }
        uint8_t tempOffset = hwConfig.tempOffset;
        board_cfg_defaults(&hwConfig);
        board_cfg_from_json(&hwConfig, b);
        hwConfig.tempOffset = tempOffset;
        hwConfig.status = HW_USER;
        cJSON_Delete(root);
        saveHwConfig(&hwConfig);
        httpd_resp_sendstr(req, "ok");
        schedule_restart();
        return ESP_OK;
    }
    case CMD_HW_DETECT:
        hwConfig.status = HW_UNKNOWN;
        saveHwConfig(&hwConfig);
        httpd_resp_sendstr(req, "ok");
        schedule_restart();
        return ESP_OK;
    default:
        return httpd_resp_send_err(req, HTTPD_501_METHOD_NOT_IMPLEMENTED, "Command not implemented");
    }
}

static esp_err_t api_get_handler(httpd_req_t *req)
{
    cors_handler(req);
    char query[256];
    char val[96];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "action", val, sizeof(val)) != ESP_OK)
    {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing action");
    }
    ESP_LOGD(TAG_web, "API %s", query);
    const int action = atoi(val);

    switch (action)
    {
    case API_GET_PAGE:
        if (httpd_query_key_value(query, "page", val, sizeof(val)) != ESP_OK)
        {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing page");
        }
        return api_page(req, atoi(val));
    case API_GET_PARAM:
        if (httpd_query_key_value(query, "param", val, sizeof(val)) != ESP_OK)
        {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing param");
        }
        if (strcmp(val, "root") == 0)
            return send_json(req, getRootData(false));
        if (strcmp(val, "hw") == 0)
            return send_json(req, hw_to_flat(&hwConfig));
        if (strcmp(val, "hwState") == 0)
            return send_json(req, hw_state());
        if (strcmp(val, "chip") == 0)
            return send_json(req, chip_info_json());
        if (strcmp(val, "zbPing") == 0 || strcmp(val, "zbVersion") == 0)
        {
            // compatibility (UART1): the probe also refreshes the radio_info cache
            bool ping = strcmp(val, "zbPing") == 0;
            cJSON *r = radio_info_json(0, ping ? RADIO_OP_PING : RADIO_OP_VERSION);
            const cJSON *rs = cJSON_GetObjectItem(r, "reason");
            if (!r || (cJSON_IsString(rs) && strcmp(rs->valuestring, "busy") == 0))
            {
                cJSON_Delete(r);
                httpd_resp_set_status(req, "409 Conflict");
                httpd_resp_set_type(req, HTTPD_TYPE_TEXT);
                return httpd_resp_sendstr(req, "bridge busy");
            }
            if (!ping)
            {
                const cJSON *fw = cJSON_GetObjectItem(r, "fw");
                cJSON_AddStringToObject(r, "version", cJSON_IsString(fw) ? fw->valuestring : "");
            }
            return send_json(req, r);
        }
        if (strcmp(val, "pinState") == 0)
        {
            char ub[4] = "";
            if (httpd_query_key_value(query, "uart", ub, sizeof(ub)) == ESP_OK && (atoi(ub) == 1 || atoi(ub) == 2))
                return send_json(req, zb_ctl_pin_json(atoi(ub) - 1));
            cJSON *arr = cJSON_CreateArray();
            for (int i = 0; i < ZB_CTL_UARTS; i++)
                cJSON_AddItemToArray(arr, zb_ctl_pin_json(i));
            return send_json(req, arr);
        }
        if (strcmp(val, "radioInfo") == 0)
        {
            char ub[4] = "", fb[4] = "";
            int one = httpd_query_key_value(query, "uart", ub, sizeof(ub)) == ESP_OK ? atoi(ub) : 0;
            radio_op_t op = httpd_query_key_value(query, "refresh", fb, sizeof(fb)) == ESP_OK && atoi(fb)
                                ? RADIO_OP_VERSION
                                : RADIO_OP_CACHED;
            if (httpd_query_key_value(query, "identify", fb, sizeof(fb)) == ESP_OK && atoi(fb))
            {
                // disruptive TI BSL identification, runs in the background; poll radioInfo for the result
                const char *why = NULL;
                bool queued = radio_info_identify(one > 0 ? one - 1 : 0, &why);
                cJSON *r = cJSON_CreateObject();
                cJSON_AddBoolToObject(r, "ok", queued);
                cJSON_AddBoolToObject(r, "queued", queued);
                if (why) { cJSON_AddStringToObject(r, "reason", why); }
                return send_json(req, r);
            }
            if (one == 1 || one == 2)
            {
                cJSON *r = radio_info_json(one - 1, op);
                return r ? send_json(req, r) : httpd_resp_send_500(req);
            }
            cJSON *arr = cJSON_CreateArray();
            for (int i = 0; i < 2; i++)
            {
                cJSON *r = radio_info_json(i, op);
                if (r) { cJSON_AddItemToArray(arr, r); }
            }
            return send_json(req, arr);
        }
        if (strcmp(val, "timeZones") == 0)
        {
            cJSON *arr = cJSON_CreateArray();
            for (size_t i = 0; i < tz_count(); i++)
                cJSON_AddItemToArray(arr, cJSON_CreateString(tz_name(i)));
            return send_json(req, arr);
        }
        if (strcmp(val, "logStat") == 0)
            return send_json(req, netlog_status());
        if (strcmp(val, "refreshLogs") == 0)
        {
            snprintf(val, sizeof(val), "%d", systemCfg.refreshLogs);
            return httpd_resp_sendstr(req, val);
        }
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Unknown param");
    case API_STARTWIFISCAN:
        return httpd_resp_sendstr(req, wifi_scan_start() == ESP_OK ? "ok" : "error");
    case API_WIFISCANSTATUS:
    {
        cJSON *res = cJSON_CreateObject();
        cJSON *list = wifi_scan_results();
        cJSON_AddBoolToObject(res, "scanDone", list != NULL);
        if (list)
        {
            cJSON_AddItemToObject(res, "wifi", list);
        }
        return send_json(req, res);
    }
    case API_GET_FILELIST:
    {
        cJSON *res = cJSON_CreateObject();
        list_dir("/fs_data", "", cJSON_AddArrayToObject(res, "files"));
        return send_json(req, res);
    }
    case API_GET_FILE:
    case API_DEL_FILE:
    {
        char path[FILE_PATH_MAX];
        if (httpd_query_key_value(query, "filename", val, sizeof(val)) != ESP_OK)
        {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing filename");
        }
        url_decode(val);
        if (!safe_fs_path(val, path, sizeof(path)))
        {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad filename");
        }
        if (action == API_DEL_FILE)
        {
            return httpd_resp_sendstr(req, unlink(path) == 0 ? "ok" : "error");
        }
        return send_file(req, path);
    }
    case API_CMD:
        return api_cmd(req, query);
    default:
        return httpd_resp_send_err(req, HTTPD_501_METHOD_NOT_IMPLEMENTED, "Action not implemented");
    }
}

static httpd_uri_t api_get_uri = {
    .uri = "/api",
    .method = HTTP_GET,
    .handler = api_get_handler,
    .user_ctx = NULL};

// ---------- POST /saveParams (urlencoded form) ----------

// Lays form string values over a serialized config, keeping each item's JSON type.
static void overlay_form(cJSON *cfg, const cJSON *form)
{
    const cJSON *f;
    cJSON_ArrayForEach(f, form)
    {
        cJSON *cur = cJSON_GetObjectItem(cfg, f->string);
        if (!cur || !cJSON_IsString(f))
        {
            continue;
        }
        const char *v = f->valuestring;
        cJSON *nv = NULL;
        if (cJSON_IsBool(cur))
        {
            nv = cJSON_CreateBool(strcmp(v, "on") == 0 || strcmp(v, "true") == 0 || strcmp(v, "1") == 0);
        }
        else if (cJSON_IsNumber(cur))
        {
            nv = cJSON_CreateNumber(atof(v));
        }
        else if (cJSON_IsString(cur))
        {
            nv = cJSON_CreateString(v);
        }
        if (nv)
        {
            cJSON_ReplaceItemInObject(cfg, f->string, nv);
        }
    }
}

static cJSON *parse_form(char *body)
{
    cJSON *form = cJSON_CreateObject();
    char *save = NULL;
    for (char *pair = strtok_r(body, "&", &save); pair; pair = strtok_r(NULL, "&", &save))
    {
        char *eq = strchr(pair, '=');
        if (!eq)
        {
            continue;
        }
        *eq = '\0';
        url_decode(pair);
        url_decode(eq + 1);
        cJSON_DeleteItemFromObject(form, pair);
        cJSON_AddStringToObject(form, pair, eq + 1);
    }
    return form;
}

// Generic save for plain config pages: serialize the current config, overlay the form
// (unchecked checkboxes default to 0), deserialize back and persist.
static esp_err_t save_cfg_page(int page, cJSON *form, bool *restart)
{
    static const char *const mqtt_checks[] = {"mqttEnable", "mqttDiscovery", "mqttHomed", NULL};
    static const char *const vpn_checks[] = {"wgEnable", "wgMakeDefault", NULL};
    static const char *const log_checks[] = {"logStdout", "logUdpEn", "logTcpEn", "logHttpEn", "logMqttEn", "logSseEn", NULL};
    cJSON *cfg = cJSON_CreateObject();
    const char *const *checks;

    if (page == API_PAGE_MQTT)
    {
        serializeMqttConfigToJson(&mqttCfg, cfg, mqttSuffixKey);
        checks = mqtt_checks;
    }
    else if (page == API_PAGE_LOGS)
    {
        serializeLogConfigToJson(&logCfg, cfg);
        checks = log_checks;
    }
    else // API_PAGE_VPN
    {
        serializeVpnConfigToJson(&vpnCfg, cfg, NULL);
        checks = vpn_checks;
    }
    for (size_t i = 0; checks[i]; i++)
    {
        if (!cJSON_GetObjectItem(form, checks[i]))
        {
            cJSON_AddStringToObject(form, checks[i], "0");
        }
    }
    overlay_form(cfg, form);
    if (page == API_PAGE_MQTT)
    {
        deserializeMqttConfigFromJson(&mqttCfg, cfg, mqttSuffixKey);
        saveMqttConfig(&mqttCfg);
        *restart = true; // the client starts at boot
    }
    else if (page == API_PAGE_LOGS)
    {
        deserializeLogConfigFromJson(&logCfg, cfg); // clamps level / ports to valid values
        saveLogConfig(&logCfg);
        netlog_apply(); // sinks start/stop at runtime, no reboot
    }
    else
    {
        deserializeVpnConfigFromJson(&vpnCfg, cfg);
        saveVpnConfig(&vpnCfg);
        *restart = true; // the tunnel is brought up at boot
    }
    cJSON_Delete(cfg);
    return ESP_OK;
}

// UARTs page: bridge TCP ports (bound at boot -> restart when changed). NULL = ok, else the error text.
static const char *save_uart_ports(const cJSON *form, bool *restart)
{
    int p1 = hwConfig.uart1.tcpPort, p2 = hwConfig.uart2.tcpPort;
    const cJSON *it;
    if (cJSON_IsString(it = cJSON_GetObjectItem(form, "uart1TcpPort")))
        p1 = atoi(it->valuestring);
    if (cJSON_IsString(it = cJSON_GetObjectItem(form, "uart2TcpPort")))
        p2 = atoi(it->valuestring);
    if (p1 < 1 || p1 > 65535 || p2 < 1 || p2 > 65535)
        return "TCP port must be 1..65535";
    if (p1 == p2)
        return "UART1 and UART2 TCP ports must differ";
    static const int reserved[] = {80, 443, 8765}; // web, MT bridge
    for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); i++)
        if (p1 == reserved[i] || p2 == reserved[i])
            return "TCP port is reserved (80, 443, 8765)";
    // roles (uart1Role / uart2Role): applied at once, no restart
    UartConfig *uc[2] = {&hwConfig.uart1, &hwConfig.uart2};
    for (int i = 0; i < 2; i++)
    {
        char k[12];
        snprintf(k, sizeof(k), "uart%dRole", i + 1);
        if (!cJSON_IsString(it = cJSON_GetObjectItem(form, k)))
            continue;
        int r = atoi(it->valuestring);
        if (r < 0 || r >= UART_ROLE_MAX)
            return "Bad UART role";
        if (uc[i]->uartRole != (uart_role_t)r)
        {
            uc[i]->uartRole = (uart_role_t)r;
            saveHwConfig(&hwConfig);
            zb_ctl_set_role(i, uc[i]->uartRole);
            radio_info_set_role(i, uc[i]->uartRole);
        }
    }
    if (p1 != hwConfig.uart1.tcpPort || p2 != hwConfig.uart2.tcpPort)
    {
        hwConfig.uart1.tcpPort = p1;
        hwConfig.uart2.tcpPort = p2;
        saveHwConfig(&hwConfig);
        *restart = true;
    }
    return NULL;
}

static esp_err_t save_params_handler(httpd_req_t *req)
{
    if (req->content_len <= 0 || req->content_len > MAX_POST_SIZE)
    {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad body size");
    }
    char *body = calloc(1, req->content_len + 1);
    if (!body)
    {
        return httpd_resp_send_500(req);
    }
    int got = 0;
    while (got < req->content_len)
    {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT)
        {
            continue;
        }
        if (n <= 0)
        {
            free(body);
            return httpd_resp_send_500(req);
        }
        got += n;
    }
    cJSON *form = parse_form(body);
    free(body);

    int page = getIntFromJson(form, "pageId", -1);
    const cJSON *pid = cJSON_GetObjectItem(form, "pageId");
    if (cJSON_IsString(pid))
    {
        page = atoi(pid->valuestring);
    }

    bool restart = false;
    esp_err_t err = ESP_OK;
    switch (page)
    {
    case API_PAGE_GENERAL:
    {
        const cJSON *h = cJSON_GetObjectItem(form, hostnameKey);
        if (cJSON_IsString(h) && h->valuestring[0] && strcmp(h->valuestring, networkCfg.hostname) != 0)
        {
            strlcpy(networkCfg.hostname, h->valuestring, sizeof(networkCfg.hostname));
            saveNetworkConfig(&networkCfg);
            restart = true;
        }
        cJSON *cfg = cJSON_CreateObject();
        serializeSystemConfigToJson(&systemCfg, cfg);
        // the page names the zone field timeZoneName; unchecked checkboxes are absent from the form
        const cJSON *tz = cJSON_GetObjectItem(form, timeZoneNameKey);
        if (cJSON_IsString(tz))
        {
            cJSON_AddStringToObject(form, timeZoneKey, tz->valuestring);
        }
        static const char *const checks[] = {"disableLedPwr", "disableLedUSB", "nightMode", "autoIns"};
        for (size_t i = 0; i < sizeof(checks) / sizeof(checks[0]); i++)
        {
            if (!cJSON_GetObjectItem(form, checks[i]))
            {
                cJSON_AddStringToObject(form, checks[i], "0");
            }
        }
        overlay_form(cfg, form);
        deserializeSystemConfigFromJson(&systemCfg, cfg);
        cJSON_Delete(cfg);
        saveSystemConfig(&systemCfg);
        per_apply_config();
        timesync_apply();
        break;
    }
    case API_PAGE_NETWORK:
    {
        cJSON *cfg = cJSON_CreateObject();
        serializeNetworkConfigToJson(&networkCfg, cfg);
        overlay_form(cfg, form);
        deserializeNetworkConfigFromJson(&networkCfg, cfg);
        cJSON_Delete(cfg);
        saveNetworkConfig(&networkCfg);
        restart = true;
        break;
    }
    case API_PAGE_HARDWARE:
    {
        ThisConfigStruct tmp = hwConfig;
        hw_from_form(&tmp, form);
        const UartConfig *uu[2] = {&tmp.uart1, &tmp.uart2};
        static char pin_err[64];
        for (int i = 0; i < 2; i++)
        {
            bool tx_bad = uu[i]->txPin != GPIO_NUM_NC && !GPIO_IS_VALID_OUTPUT_GPIO(uu[i]->txPin);
            bool rx_bad = uu[i]->rxPin != GPIO_NUM_NC && !GPIO_IS_VALID_GPIO(uu[i]->rxPin);
            if (tx_bad || rx_bad)
            {
                snprintf(pin_err, sizeof(pin_err), "UART%d: GPIO %d cannot be used as %s", i + 1,
                         tx_bad ? uu[i]->txPin : uu[i]->rxPin, tx_bad ? "TX (input-only pin)" : "RX");
                cJSON_Delete(form);
                return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, pin_err);
            }
        }
        hwConfig = tmp;
        saveHwConfig(&hwConfig);
        restart = true;
        break;
    }
    case API_PAGE_MQTT:
    case API_PAGE_VPN:
    case API_PAGE_LOGS:
        err = save_cfg_page(page, form, &restart);
        break;
    case API_PAGE_UARTS:
    {
        const char *bad = save_uart_ports(form, &restart);
        if (bad)
        {
            cJSON_Delete(form);
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, bad);
        }
        break;
    }
    default:
        err = ESP_ERR_NOT_SUPPORTED;
    }
    cJSON_Delete(form);

    if (err != ESP_OK)
    {
        return httpd_resp_send_err(req, HTTPD_501_METHOD_NOT_IMPLEMENTED, "Saving this page is not implemented");
    }
    httpd_resp_sendstr(req, restart ? "restart" : "ok"); // the UI shows the reboot wait only for "restart"
    if (restart)
    {
        schedule_restart();
    }
    return ESP_OK;
}

static httpd_uri_t save_params_uri = {
    .uri = "/saveParams",
    .method = HTTP_POST,
    .handler = save_params_handler,
    .user_ctx = NULL};


esp_err_t api_init(httpd_handle_t server)
{
    const char *base_path = "/fs_data";
    static struct file_server_data *server_data = NULL;
    if (server_data)
    {
        ESP_LOGE(TAG_web, "File server already started");
        return ESP_ERR_INVALID_STATE;
    }
    server_data = calloc(1, sizeof(struct file_server_data));
    if (!server_data)
    {
        ESP_LOGE(TAG_web, "Failed to allocate memory for server data");
        return ESP_ERR_NO_MEM;
    }
    strlcpy(server_data->base_path, base_path,
            sizeof(server_data->base_path));

    // Set user context for next handlers
    // save_element.user_ctx = server_data;
    // ota_firmware_update.user_ctx = server_data;
    // save_config.user_ctx = server_data;

    file_download.user_ctx = server_data;
    api_get_uri.user_ctx = server_data;

    CHECK(httpd_register_uri_handler(server, &cors_options_uri));
    CHECK(events_register(server));
    CHECK(netlog_register(server));
    CHECK(backup_register(server));
    CHECK(partmgr_register(server));
    CHECK(httpd_register_uri_handler(server, &api_get_uri));
    CHECK(httpd_register_uri_handler(server, &save_params_uri));
    CHECK(ota_register(server));
    CHECK(mtproxy_register(server));
    CHECK(wsbridge_register(server));
    CHECK(httpd_register_uri_handler(server, &file_download));

    // CHECK(httpd_register_uri_handler(server, &save_element));
    // CHECK(httpd_register_uri_handler(server, &ota_firmware_update));
    // CHECK(httpd_register_uri_handler(server, &save_config));

    return ESP_OK;
}
