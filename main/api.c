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

    ESP_LOGE(TAG_web, "filename: %s", filename);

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

    ESP_LOGW(TAG_web, "File GET %s", req->uri);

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
        cJSON_AddNumberToObject(json, "wifiConn", vars.connectedWifi ? 1 : 0); // to-do remove
        cJSON_AddNumberToObject(json, "wifiSpd", vars.wifiSpeed);

        // cJSON_AddStringToObject(json, "wifiMac", "66:77:88:99:AA:BB");
        cJSON_AddNumberToObject(json, wifiModeKey, 1);

        cJSON_AddNumberToObject(json, "wifiDhcp", networkCfg.wifiDhcp ? 1 : 0);
        cJSON_AddNumberToObject(json, "wifiConn", 1);

        cJSON_AddStringToObject(json, wifiSsidKey, networkCfg.wifiSsid);

        if (true) // WiFi.status() == WL_CONNECTED
        {
            cJSON_AddNumberToObject(json, "wifiRssi", -50);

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

    // to do change fo real values
    cJSON_AddNumberToObject(json, "u1cln", 1);
    cJSON_AddNumberToObject(json, "u1time", 9565468);
    cJSON_AddNumberToObject(json, "u1rx", 56412);
    cJSON_AddNumberToObject(json, "u1tx", 45654);

    cJSON_AddNumberToObject(json, "u2cln", 0);
    cJSON_AddNumberToObject(json, "u2time", 654841);
    cJSON_AddNumberToObject(json, "u2rx", 116);
    cJSON_AddNumberToObject(json, "u2tx", 14);

    return json;
}

void handleRoot(httpd_req_t *req)
{

    cJSON *json = getRootData(false);

    char *json_str = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);

    ESP_LOGW("handleRoot", "JSON: %s", json_str);

    httpd_resp_set_hdr(req, "Content-Type", "application/json");

    httpd_resp_send(req, json_str, strlen(json_str));

    free(json_str);
}

void handleGeneral(httpd_req_t *req)
{
    cJSON *json = cJSON_CreateObject();
    serializeSystemConfigToJson(&systemCfg, json);

    // to do to remove
    cJSON_AddNumberToObject(json, hwLedUsbIsKey, 1);
    cJSON_AddNumberToObject(json, hwLedPwrIsKey, 1);
    // to do to remove

    char *json_str = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);

    ESP_LOGW("handleGeneral", "JSON: %s", json_str);

    httpd_resp_set_hdr(req, "Content-Type", "application/json");
    httpd_resp_send(req, json_str, strlen(json_str));
    free(json_str);
}

void handleNetwork(httpd_req_t *req)
{
    cJSON *json = cJSON_CreateObject();
    serializeNetworkConfigToJson(&networkCfg, json);

    char *json_str = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);

    ESP_LOGW("handleNetwork", "JSON: %s", json_str);

    httpd_resp_set_hdr(req, "Content-Type", "application/json");
    httpd_resp_send(req, json_str, strlen(json_str));
    free(json_str);
}

void handleUarts(httpd_req_t *req)
{
    cJSON *json = cJSON_CreateObject();

    // cJSON_AddNumberToObject(json, uart1BaudKey, systemCfg.uart1Baud);
    // cJSON_AddNumberToObject(json, uart2BaudKey, systemCfg.uart2Baud);
    // cJSON_AddNumberToObject(json, uart3BaudKey, systemCfg.uart3Baud);
    serializeHwConfigToJson(&hwConfig, json, NULL);

    char *json_str = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);

    ESP_LOGW("handleUarts", "JSON: %s", json_str);

    httpd_resp_set_hdr(req, "Content-Type", "application/json");
    httpd_resp_send(req, json_str, strlen(json_str));
    free(json_str);
}

void handleMqtt(httpd_req_t *req)
{
    cJSON *json = cJSON_CreateObject();
    serializeMqttConfigToJson(&mqttCfg, json, mqttSuffixKey);
    char *json_str = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);

    ESP_LOGW("handleMqtt", "JSON: %s", json_str);

    httpd_resp_set_hdr(req, "Content-Type", "application/json");
    httpd_resp_send(req, json_str, strlen(json_str));
    free(json_str);
}

void handleVpn(httpd_req_t *req)
{
    cJSON *json = cJSON_CreateObject();
    serializeVpnConfigToJson(&vpnCfg, json, NULL);
    char *json_str = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);

    ESP_LOGW("handleVpn", "JSON: %s", json_str);

    httpd_resp_set_hdr(req, "Content-Type", "application/json");
    httpd_resp_send(req, json_str, strlen(json_str));
    free(json_str);
}

void handleTools(httpd_req_t *req)
{
    cJSON *json = cJSON_CreateObject();
    serializeHwConfigToJson(&hwConfig, json, NULL);

    char *json_str = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);

    ESP_LOGW("handleTools", "JSON: %s", json_str);

    httpd_resp_set_hdr(req, "Content-Type", "application/json");
    httpd_resp_send(req, json_str, strlen(json_str));
    free(json_str);
}

static esp_err_t api_get_handler(httpd_req_t *req)
{
    cors_handler(req);

    ESP_LOGW(TAG_web, "API GET %s", req->uri);
    char page[32];
    if (httpd_req_get_url_query_str(req, page, sizeof(page)) == ESP_OK)
    {
        char param[32];
        if (httpd_query_key_value(page, "page", param, sizeof(param)) == ESP_OK)
        {
            int page_num = atoi(param);
            const char *filepath = NULL;
            switch (page_num)
            {
            case API_PAGE_ROOT:
                handleRoot(req);
                break;
            case API_PAGE_GENERAL:
                handleGeneral(req);
                break;
            case API_PAGE_NETWORK:
                handleNetwork(req);
                break;
            case API_PAGE_UARTS:
                // handleSerial();
                handleUarts(req);
                break;
            case API_PAGE_SECURITY:
                // handleSecurity();
                break;
            case API_PAGE_TOOLS:
                // handleGeneral(req);
                handleTools(req);
                break;
            case API_PAGE_ABOUT:
                break;
            case API_PAGE_MQTT:
                handleMqtt(req);
                break;
            case API_PAGE_VPN:
                handleVpn(req);
                break;
            default:
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid page");
                return ESP_FAIL;
            }
            return true; // send_file(req, filepath);
        }
    }
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing page parameter");
    return ESP_FAIL;
}

static httpd_uri_t api_get_uri = {
    .uri = "/api",
    .method = HTTP_GET,
    .handler = api_get_handler,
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
    CHECK(httpd_register_uri_handler(server, &file_download));

    // CHECK(httpd_register_uri_handler(server, &save_element));
    // CHECK(httpd_register_uri_handler(server, &ota_firmware_update));
    // CHECK(httpd_register_uri_handler(server, &save_config));

    // xTaskCreate(sendEvents, "sendEvents", 4096, NULL, 5, NULL);

    return ESP_OK;
}
