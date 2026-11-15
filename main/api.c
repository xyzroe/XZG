#include "api.h"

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
typedef struct sse_client
{
    int fd;
    httpd_handle_t hd;
    httpd_req_t *req;
    struct sse_client *next;
    TaskHandle_t task_handle;
    bool active; // Добавляем флаг активности
} sse_client_t;

static sse_client_t *clients = NULL;
static SemaphoreHandle_t clients_mutex;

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

        rtc_cpu_freq_config_t freq_config;
        rtc_clk_cpu_freq_get_config(&freq_config);

        cJSON_AddNumberToObject(json, "espFreq", freq_config.freq_mhz);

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
    snprintf(temp_str, sizeof(temp_str), "%.1f", readTemp2(false));
    cJSON_AddStringToObject(json, "deviceTemp", temp_str);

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

    cJSON_AddStringToObject(json, "VERSION", VERSION);
    cJSON_AddStringToObject(json, "deviceId", vars.deviceId);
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
static void schedule_restart(void)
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
    case API_PAGE_UARTS:
    case API_PAGE_TOOLS:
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
        // only the hostname is applied by this firmware so far
        const cJSON *h = cJSON_GetObjectItem(form, hostnameKey);
        if (cJSON_IsString(h) && h->valuestring[0])
        {
            strlcpy(networkCfg.hostname, h->valuestring, sizeof(networkCfg.hostname));
            saveNetworkConfig(&networkCfg);
            restart = true;
        }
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
        hw_from_form(&hwConfig, form);
        saveHwConfig(&hwConfig);
        restart = true;
        break;
    default:
        err = ESP_ERR_NOT_SUPPORTED;
    }
    cJSON_Delete(form);

    if (err != ESP_OK)
    {
        return httpd_resp_send_err(req, HTTPD_501_METHOD_NOT_IMPLEMENTED, "Saving this page is not implemented");
    }
    httpd_resp_sendstr(req, "ok");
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

/*
static void remove_client(sse_client_t *client)
{
    if (!client)
        return;

    xSemaphoreTake(clients_mutex, portMAX_DELAY);

    // Удаляем клиента из списка
    if (clients == client)
    {
        clients = client->next;
    }
    else
    {
        sse_client_t *prev = clients;
        while (prev && prev->next != client)
        {
            prev = prev->next;
        }
        if (prev)
        {
            prev->next = client->next;
        }
    }

    // Завершаем задачу клиента, если она существует
    if (client->task_handle)
    {
        vTaskDelete(client->task_handle);
    }

    free(client);

    xSemaphoreGive(clients_mutex);
}

static void client_task(void *pvParameters)
{
    sse_client_t *client = (sse_client_t *)pvParameters;

    while (true)
    {
        // Задержка между отправками сообщений
        vTaskDelay(pdMS_TO_TICKS(3000));

        // Проверяем, активен ли клиент
        xSemaphoreTake(clients_mutex, portMAX_DELAY);
        if (!client->active || !client->req)
        {
            ESP_LOGW(TAG_web, "Client %d disconnected or invalid", client->fd);
            xSemaphoreGive(clients_mutex);
            break; // Выходим из цикла, если клиент отключился
        }
        xSemaphoreGive(clients_mutex);

        // Формируем сообщение
        char event[] = "data";
        char message[] = "test";
        char buffer[1024];
        snprintf(buffer, sizeof(buffer), "event: %s\ndata: %s\n\n", event, message);

        // Попытка отправить сообщение клиенту
        esp_err_t err = httpd_resp_send_chunk(client->req, buffer, strlen(buffer));
        if (err != ESP_OK)
        {
            ESP_LOGE(TAG_web, "Failed to send event to client %d, error: %d", client->fd, err);

            xSemaphoreTake(clients_mutex, portMAX_DELAY);
            client->active = false; // Помечаем клиента как неактивного
            xSemaphoreGive(clients_mutex);

            break; // Выходим из цикла при ошибке
        }
    }

    // Удаляем клиента, если задача завершена
    remove_client(client);
    vTaskDelete(NULL);
}

// Обновляем events_handler
static esp_err_t events_handler(httpd_req_t *req)
{
    ESP_LOGW(TAG_web, "events_handler url %s", req->uri);

    httpd_resp_set_type(req, "text/event-stream");
    httpd_resp_set_hdr(req, "Connection", "keep-alive");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

    sse_client_t *client = malloc(sizeof(sse_client_t));
    if (!client)
    {
        return ESP_FAIL;
    }

    client->fd = httpd_req_to_sockfd(req);
    client->hd = req->handle;
    client->req = req;
    client->next = NULL;
    client->task_handle = NULL;
    client->active = true; // Устанавливаем флаг активности

    xSemaphoreTake(clients_mutex, portMAX_DELAY);
    client->next = clients;
    clients = client;
    xSemaphoreGive(clients_mutex);

    // Отправляем начальное сообщение
    send_sse_message("open", "A new client has connected");

    // send 10 msg with delay 1 sec
    for (int i = 0; i < 10; i++)
    {
        char data[64];
        snprintf(data, sizeof(data), "number of clients: %d", i);
        send_sse_message("data", data);
        vTaskDelay(pdMS_TO_TICKS(1000)); // Delay for 1 second
    }

    xTaskCreate(client_task, "client_task", 4096, client, 5, &client->task_handle);
    if (client->task_handle == NULL)
    {
        ESP_LOGE(TAG_web, "Failed to create client task");
        remove_client(client);
        return ESP_FAIL;
    }

    return ESP_OK;
}

// Обновляем send_sse_message
void send_sse_message(const char *event, const char *message)
{
    if (!clients)
    {
        return; // Если нет клиентов, выходим
    }

    xSemaphoreTake(clients_mutex, portMAX_DELAY);

    char buffer[1024];
    snprintf(buffer, sizeof(buffer), "event: %s\ndata: %s\n\n", event, message);

    sse_client_t *current = clients;
    sse_client_t *prev = NULL;

    while (current)
    {
        // Проверяем, активен ли клиент и валиден ли его запрос
        if (!current->active || !current->req)
        {
            // Клиент неактивен или req недействителен - удаляем его
            sse_client_t *to_remove = current;
            current = current->next;

            if (prev)
                prev->next = current;
            else
                clients = current;

            remove_client(to_remove);
            continue;
        }

        // Попытка отправить данные клиенту
        esp_err_t err = httpd_resp_send_chunk(current->req, buffer, strlen(buffer));
        if (err != ESP_OK)
        {
            // Ошибка отправки - помечаем клиента как неактивного
            current->active = false;
            ESP_LOGE(TAG_web, "Failed to send event to client %d, error: %d", current->fd, err);
        }

        prev = current;
        current = current->next;
    }

    xSemaphoreGive(clients_mutex);
}

void sendEvents(void *pvParameters)
{
    int i = 0;
    while (true)
    {
        ESP_LOGW(TAG_web, "sendEvents enter");
        // Make string with data
        char data[64];
        snprintf(data, sizeof(data), "number of clients: %d", i);

        send_sse_message("open", data);

        i++;
        ESP_LOGW(TAG_web, "sendEvents exit");
        vTaskDelay(pdMS_TO_TICKS(3000)); // Delay for 10 seconds
    }
}

static httpd_uri_t events_uri = {
    .uri = "/events",
    .method = HTTP_GET,
    .handler = events_handler,
    .user_ctx = NULL};
*/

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
    // events_uri.user_ctx = server_data;

    // Initialize the clients mutex
    clients_mutex = xSemaphoreCreateMutex();

    CHECK(httpd_register_uri_handler(server, &cors_options_uri));
    // CHECK(httpd_register_uri_handler(server, &events_uri));
    CHECK(httpd_register_uri_handler(server, &api_get_uri));
    CHECK(httpd_register_uri_handler(server, &save_params_uri));
    CHECK(ota_register(server));
    CHECK(httpd_register_uri_handler(server, &file_download));

    // CHECK(httpd_register_uri_handler(server, &save_element));
    // CHECK(httpd_register_uri_handler(server, &ota_firmware_update));
    // CHECK(httpd_register_uri_handler(server, &save_config));

    // xTaskCreate(sendEvents, "sendEvents", 4096, NULL, 5, NULL);

    return ESP_OK;
}
