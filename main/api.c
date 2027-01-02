#include "i18n_dl.h"
#include "board.h"
#include "net6.h"
#include "heapdiag.h"
#include "sdkconfig.h"
#if CONFIG_SPIRAM
#include "esp_psram.h"
#if CONFIG_IDF_TARGET_ESP32S3
#include "esp_efuse.h"
#include "esp_efuse_table.h"
#endif
#include "utils/fs.h"
#endif
#include "mqtt.h"
#include "chip.h"
#include "pins.h"
#include "access.h"
#include "captive.h"
#include "api.h"
#include "wg.h"
#include "backup.h"
#include "ldr_handoff.h"
#include "fsapi.h"
#include "partmgr.h"
#include "ble_glue.h"
#include "ir_glue.h"
#include "netlog.h"
#include "fwupdate_logic.h"
#include "fwupdate.h"
#if CONFIG_XZG_ZIGBEE
#include "zigbee_api.h"
#include "zbota_api.h"
#include "zigbee_glue.h"
#include "zb_core.h"
#endif
#include "automation_api.h"
#include "automation_glue.h" // au_glue_cfg: the Modules card of the General page
#include "radio_scan.h"
#include "radio_ops.h"
#include "esp_wifi.h" // wifiCh (esp_wifi_sta_get_ap_info)
#include "wifi.h"     // wifi_apply_tx_power, wifi_get_tx_power
#include "radio_flash.h" // also without the coordinator (CONFIG_XZG_ZIGBEE_RADIO_FLASH)
#include "driver/gpio.h"

static const char *TAG_web = "WEB_SERVER";

/* Max length a file path can have on storage */
#define FILE_PATH_MAX (ESP_VFS_PATH_MAX + CONFIG_SPIFFS_OBJ_NAME_LEN)
// Content-Security-Policy of the HTML pages (tools/web/devserver.mjs sends the same one)
#define WEB_CSP                                                                                                   \
    "default-src 'self'; script-src 'self' 'unsafe-inline'; style-src 'self' 'unsafe-inline'; img-src 'self' data: https:; " \
    "connect-src 'self' https: ws: wss:; object-src 'none'; base-uri 'self'; form-action 'self'"

#define IS_FILE_EXT(filename, ext) \
    (strlen(filename) >= strlen(ext) && strcasecmp(&filename[strlen(filename) - strlen(ext)], ext) == 0)

#define BUFFSIZE 1024
#define MAX_POST_SIZE 4096
/* Max size of an individual file. Make sure this
 * value is same as that set in upload_script.html */
#define MAX_FILE_SIZE (200 * 1024) // 200 KB
#define MAX_FILE_SIZE_STR "200KB"
/* File send chunk, allocated per request (not kept while idle) */
#define SCRATCH_BUFSIZE 4096
struct file_server_data
{
    /* Base path of file storage */
    char base_path[ESP_VFS_PATH_MAX + 1];
};

// Define a structure for URI-to-filepath mapping
typedef struct
{
    const char *uri;
    const char *filepath;
} uri_filepath_map_t;

static const uri_filepath_map_t uri_filepath_map[] = {
    {"/login", "/html/login.html"},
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
        size_t n = strlen(uri_filepath_map[i].uri);
        // the query does not count: a failed login redirects to /login?e=1, which must still be the login form
        if (strncmp(uri, uri_filepath_map[i].uri, n) == 0 && (uri[n] == '\0' || uri[n] == '?' || uri[n] == '#'))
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

    bool is_gz = IS_FILE_EXT(filename, ".gz");
    char *base_filename = NULL;
    if (is_gz)
    {
        base_filename = strndup(filename, strlen(filename) - 3);
        if (!base_filename)
        {
            ESP_LOGE(TAG_web, "no mem for base name");
            return ESP_ERR_NO_MEM;
        }
        filename = base_filename;
    }

    const char *type = "text/plain";
    for (size_t i = 0; i < sizeof(content_types) / sizeof(content_types[0]); ++i)
    {
        if (IS_FILE_EXT(filename, content_types[i].ext))
        {
            type = content_types[i].type;
            break;
        }
    }
    httpd_resp_set_type(req, type);
    // web UI files change between firmware releases; without this header browsers keep serving a
    // stale copy from their heuristic cache (dashboard updates only after a manual page reload)
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    // no MIME sniffing of uploaded/served files; the device URL is not leaked to GitHub or other links
    // (no X-Frame-Options: the UI is embedded as an iframe panel in Home Assistant)
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "Referrer-Policy", "same-origin");
    if (strcmp(type, "text/html") == 0)
    {
        // no frame-ancestors: the UI is embedded in Home Assistant (owner decision O2, issue #406). Inline scripts stay
        // allowed (the pages use them); the policy stops object/base/form hijacking and limits where data can go.
        httpd_resp_set_hdr(req, "Content-Security-Policy", WEB_CSP);
    }
    free(base_filename);
    return is_gz ? httpd_resp_set_hdr(req, "Content-Encoding", "gzip") : ESP_OK;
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

static esp_err_t send_file(httpd_req_t *req, const char *filepath, const char *etag)
{
    FILE *fd = fopen(filepath, "r");
    if (!fd)
    {
        ESP_LOGE(TAG_web, "open failed: %s", filepath);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to open file");
        return ESP_FAIL;
    }
    setvbuf(fd, NULL, _IONBF, 0); // reads go straight into the chunk below; stdio would add its own 4 KB buffer (LittleFS block size)

    struct stat file_stat;
    if (stat(filepath, &file_stat) == -1)
    {
        ESP_LOGE(TAG_web, "stat failed: %s", filepath);
        fclose(fd);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to stat file");
        return ESP_FAIL;
    }

    set_content_type_from_file(req, filepath);
    if (etag) { httpd_resp_set_hdr(req, "ETag", etag); }

    struct file_server_data *server_data = (struct file_server_data *)req->user_ctx;
    if (!server_data)
    {
        ESP_LOGE(TAG_web, "no server data");
        fclose(fd);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Server data is NULL");
        return ESP_FAIL;
    }

    char *chunk = malloc(SCRATCH_BUFSIZE);
    if (!chunk)
    {
        ESP_LOGE(TAG_web, "no scratch buf");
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
                free(chunk);
                fclose(fd);
                ESP_LOGE(TAG_web, "send failed");
                httpd_resp_sendstr_chunk(req, NULL);
                httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to send file");
                return ESP_FAIL;
            }
        }
    } while (chunksize > 0);

    free(chunk);
    fclose(fd);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

////////////////////////////////////////////////////////////////////////////////
static esp_err_t download_get_handler(httpd_req_t *req)
{

    char filepath[FILE_PATH_MAX];
    struct stat file_stat;

    // Determine the file path
    const char *uri = req->uri;
    if (!strncmp(uri, "/json/lang.json", 15) && (!uri[15] || uri[15] == '?'))
    {
        esp_err_t le = i18n_serve(req); // the one language file (i18n_dl.c); not downloaded: the image file below
        if (le != ESP_ERR_NOT_FOUND) return le;
        uri = "/json/lang.json";
    }
    const char *mapped_filepath = get_mapped_filepath(uri);
    if (mapped_filepath)
    {
        uri = mapped_filepath;
    }

    const char *filename = get_path_from_uri(filepath, ((struct file_server_data *)req->user_ctx)->base_path,
                                             uri, sizeof(filepath));
    if (!filename)
    {
        ESP_LOGE(TAG_web, "path too long");
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Filename too long");
        return ESP_FAIL;
    }

    // Check if the path is a directory or does not have an extension
    if (!mapped_filepath && (is_directory(req->uri) || !has_extension(req->uri)))
    {
        strlcpy(filepath, "/fs_data/html/loader.html", sizeof(filepath));
    }

    if (stat(filepath, &file_stat) == -1)
    {
        strcat(filepath, ".gz");
        if (stat(filepath, &file_stat) == -1)
        {
            httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "File does not exist");
            return ESP_FAIL;
        }
    }

    // ETag = web FS revision + size + mtime: the browser revalidates (Cache-Control: no-cache) and gets a 304
    // without a body instead of the whole file again. Saves the file, its buffers and the TCP send queue per request.
    char etag[80] = "";
    const char *rev = fwu_fs_rev();
    if (rev[0] && !strstr(rev, "dirty") && strcmp(rev, "nogit") != 0) // a build without git has no real revision: no ETag
    {
        if (file_stat.st_mtime > 0) // files written at run time have a time, the FS image's files do not
            snprintf(etag, sizeof(etag), "\"%s-%lx-%llx\"", rev, (unsigned long)file_stat.st_size, (unsigned long long)file_stat.st_mtime);
        else
            snprintf(etag, sizeof(etag), "\"%s-%lx\"", rev, (unsigned long)file_stat.st_size);
        char inm[sizeof(etag)];
        if (httpd_req_get_hdr_value_str(req, "If-None-Match", inm, sizeof(inm)) == ESP_OK && strcmp(inm, etag) == 0)
        {
            httpd_resp_set_status(req, "304 Not Modified");
            httpd_resp_set_hdr(req, "ETag", etag);
            httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
            return httpd_resp_send(req, NULL, 0);
        }
    }
    return send_file(req, filepath, etag[0] ? etag : NULL);
}

static httpd_uri_t file_download = {
    .uri = "/*", // Match all URIs of type /path/to/file
    .method = HTTP_GET,
    .handler = download_get_handler,
    .user_ctx = NULL};

static esp_err_t cors_handler(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type, Authorization");

    if (req->method == HTTP_OPTIONS)
    {
        httpd_resp_send(req, HTTPD_200, HTTPD_RESP_USE_STRLEN);
    }
    return ESP_OK;
}

static httpd_uri_t cors_options_uri = {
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
        const char *chip_model = get_chip_model();
        cJSON_AddStringToObject(json, "espModel", chip_model);

        esp_chip_info_t chip_info;
        esp_chip_info(&chip_info);

        cJSON_AddNumberToObject(json, "espCores", chip_info.cores);

        cJSON_AddNumberToObject(json, "espFreq", esp_clk_cpu_freq() / 1000000);

        uint32_t flash_size = 0;
        if (esp_flash_get_physical_size(NULL, &flash_size) != ESP_OK || flash_size == 0)
        {
            esp_flash_get_size(NULL, &flash_size); // image-header size when the chip cannot tell
        }
        cJSON_AddNumberToObject(json, "espFlashSize", flash_size / (1024 * 1024));
        // PSRAM the firmware really mapped (CONFIG_SPIRAM + IGNORE_NOTFOUND: boards without it run unchanged);
        // espPsramType 1 = in-package (D0WDR2-V3, PICO-V3-02), 2 = external chip (WROVER-like modules)
#if CONFIG_SPIRAM
        size_t psram = esp_psram_is_initialized() ? esp_psram_get_size() : 0;
#else
        size_t psram = 0;
#endif
        cJSON_AddNumberToObject(json, "espPsram", psram / (1024 * 1024));
        {   // ESP32-S3: in-package PSRAM per eFuse (octal modules are not usable with the quad images); 0 elsewhere
            int pkg = 0;
#if CONFIG_IDF_TARGET_ESP32S3
            uint32_t cap = 0; // eFuse PSRAM_CAP: 0 none, 1 = 8 MB, 2 = 2 MB
            if (esp_efuse_read_field_blob(ESP_EFUSE_PSRAM_CAP, &cap, 2) == ESP_OK)
                pkg = cap == 1 ? 8 : cap == 2 ? 2 : 0;
#endif
            cJSON_AddNumberToObject(json, "espPsramPkg", pkg);
        }
        cJSON_AddNumberToObject(json, "espPsramType", (chip_info.features & CHIP_FEATURE_EMB_PSRAM) ? 1 : 2);

        cJSON_AddNumberToObject(json, "espFlashType", (chip_info.features & CHIP_FEATURE_EMB_FLASH) ? 1 : 2);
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
            const bool d = networkCfg.ethDhcp;
            cJSON_AddStringToObject(json, ethIpKey, d ? noConn : getEthIpAddress());
            cJSON_AddStringToObject(json, ethMaskKey, d ? noConn : getEthSubnetMask());
            cJSON_AddStringToObject(json, ethGateKey, d ? noConn : getEthGateway());
            cJSON_AddStringToObject(json, ethDns1Key, d ? noConn : getEthDns1());
            cJSON_AddStringToObject(json, ethDns2Key, d ? noConn : getEthDns2());
            cJSON_AddStringToObject(json, "ethIPv6", noConn);
        }
    }

    // Access point card (own block: it can run without the Wi-Fi client)
    {
        char ap_ssid[33];
        uint8_t ap_ch;
        int ap_cli;
        bool ap_sec, ap_br;
        if (wifi_ap_status(ap_ssid, sizeof(ap_ssid), &ap_ch, &ap_cli, &ap_sec, &ap_br))
        {
            cJSON_AddNumberToObject(json, "apState", ap_br ? 2 : 1);
            cJSON_AddStringToObject(json, "apName", ap_ssid);
            cJSON_AddNumberToObject(json, "apChan", ap_ch);
            cJSON_AddNumberToObject(json, "apCli", ap_cli);
            cJSON_AddStringToObject(json, "apAuth", ap_sec ? "WPA2-PSK" : "Open");
            cJSON_AddStringToObject(json, "apAddr", ap_br ? (vars.connectedEther ? getEthIpAddress() : noConn) : "192.168.4.1");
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
            cJSON_AddNumberToObject(json, "wifiTxp", wifi_get_tx_power()); // 0.25 dBm units; the driver rounds down to its steps (8 dBm reads 28)
            wifi_ap_record_t apr;
            if (esp_wifi_sta_get_ap_info(&apr) == ESP_OK) { cJSON_AddNumberToObject(json, "wifiCh", apr.primary); } // channel scan: Wi-Fi overlap

            cJSON_AddStringToObject(json, wifiIpKey, getWifiIpAddress());
            cJSON_AddStringToObject(json, wifiMaskKey, getWifiSubnetMask());
            cJSON_AddStringToObject(json, wifiGateKey, getWifiGateway());
            cJSON_AddStringToObject(json, wifiDns1Key, getWifiDns1());
            cJSON_AddStringToObject(json, "wifiIPv6", getWifiIPv6Address());
        }
        else
        {
            cJSON_AddStringToObject(json, "wifiRssi", noConn);

            const bool d = networkCfg.wifiDhcp;
            cJSON_AddStringToObject(json, wifiIpKey, d ? noConn : getWifiIpAddress());
            cJSON_AddStringToObject(json, wifiMaskKey, d ? noConn : getWifiSubnetMask());
            cJSON_AddStringToObject(json, wifiGateKey, d ? noConn : getWifiGateway());
            cJSON_AddStringToObject(json, wifiDns1Key, d ? noConn : getWifiDns1());
            cJSON_AddStringToObject(json, "wifiIPv6", noConn);
        }
    }

    cJSON_AddNumberToObject(json, "uptime", esp_timer_get_time() / 1000);

    char temp_str[10];
    float chip_c;
    if (chip_temperature(&chip_c))
    {
        snprintf(temp_str, sizeof(temp_str), "%.1f", chip_c + (int8_t)hwConfig.tempOffset);
        cJSON_AddStringToObject(json, "deviceTemp", temp_str);
    }

    cJSON_AddNumberToObject(json, "espCpu", chip_cpu_load());

    // espHeap* = internal RAM (DMA-capable, the scarce one); espPsram* = external RAM (only when mapped as heap);
    // espHeapAll* = both together (what malloc() can really use). Sizes in KB.
    const uint32_t capI = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    int heapSize = heap_caps_get_total_size(capI) / 1024;
    int heapFree = heap_caps_get_free_size(capI) / 1024;
    cJSON_AddNumberToObject(json, "espHeapSize", heapSize);
    cJSON_AddNumberToObject(json, "espHeapUsed", heapSize - heapFree);
    cJSON_AddNumberToObject(json, "espHeapMin", heap_caps_get_minimum_free_size(capI) / 1024);
    cJSON_AddNumberToObject(json, "espHeapBlock", heap_caps_get_largest_free_block(capI) / 1024);

    int psSize = heap_caps_get_total_size(MALLOC_CAP_SPIRAM) / 1024;
    int psFree = heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024;
    cJSON_AddNumberToObject(json, "espPsramHeapSize", psSize);
    if (psSize > 0)
    {
        cJSON_AddNumberToObject(json, "espPsramHeapUsed", psSize - psFree);
        cJSON_AddNumberToObject(json, "espPsramHeapMin", heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM) / 1024);
        cJSON_AddNumberToObject(json, "espPsramHeapBlock", heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024);
    }
    cJSON_AddNumberToObject(json, "espHeapAllSize", heapSize + psSize);
    cJSON_AddNumberToObject(json, "espHeapAllUsed", (heapSize - heapFree) + (psSize - psFree));
    cJSON_AddNumberToObject(json, "espHeapAllMin", heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT) / 1024);

    unsigned int totalFs = 0;
    unsigned int usedFs = 0;
    if (!ota_fs_offline())
    {
        get_fs_info(&totalFs, &usedFs);
    }
    cJSON_AddNumberToObject(json, "espFsSize", totalFs);
    cJSON_AddNumberToObject(json, "espFsUsed", usedFs);
    unsigned int pTotal = 0, pUsed = 0;
    get_persist_info(&pTotal, &pUsed);
    cJSON_AddNumberToObject(json, "persistSize", pTotal);
    cJSON_AddNumberToObject(json, "persistUsed", pUsed);
    cJSON_AddStringToObject(json, "persistState", persist_state_str());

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
    if (vars.hwLed3Is)
        cJSON_AddNumberToObject(json, "led3On", per_led_on(LED_3));
    cJSON_AddNumberToObject(json, "nightActive", per_night_active());
    {
        uart_stats_t st;
        char kb[16];
        cJSON_AddNumberToObject(json, "connectedSocketStatus", uarts_clients());
        cJSON_AddNumberToObject(json, "flashMode", uarts_flash_mode() ? 1 : 0);
        for (int i = 0; i < 2; i++)
        {
            if (!uarts_port_stats(i, &st))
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
    cJSON_AddStringToObject(json, "ldrVersion", ldr_version());
    fwu_add_root(json);
    cJSON_AddStringToObject(json, deviceIdKey, systemCfg.deviceId);
    cJSON_AddStringToObject(json, ghMirrorKey, systemCfg.ghMirror); // the web takes GitHub through it too (ghUrl)
    cJSON_AddStringToObject(json, "idfVersion", chip_idf_info());
    cJSON_AddStringToObject(json, "gccVersion", chip_gcc_version());
    cJSON_AddBoolToObject(json, "mqConnect", vars.mqttConn);
    cJSON_AddStringToObject(json, "mqBroker", mqttCfg.enable ? mqttCfg.server : "-");
    mqtt_stats_t mq;
    mqtt_stats(&mq);
    cJSON_AddNumberToObject(json, "mqConnectTime", mq.connected_ms); // uptime ms of the connect, 0 = offline
    cJSON_AddNumberToObject(json, "mqPublished", mq.published);
    cJSON_AddNumberToObject(json, "mqReceived", mq.received);
    cJSON_AddNumberToObject(json, "wgEn", vpnCfg.wgEnable ? 1 : 0);
#if CONFIG_XZG_ZIGBEE
    zigbee_root_status(json); // zbOn, zbState, zbLine, ...
#endif
    ble_glue_root_status(json); // bleOn, bleRole, bleCln | bleDev
    // #363 Modules: irHw = an IR pin is assigned on Hardware (the IR module is "present");
    // auEnbl = saved automationCfg.on (engine switch, live, no reboot); absent when the build has no automations
    cJSON_AddBoolToObject(json, "irHw", hwConfig.mist.irTxPin >= 0 || hwConfig.mist.irRxPin >= 0);
#if CONFIG_XZG_AUTOMATION
    cJSON_AddBoolToObject(json, "auEnbl", automationCfg.on);
#endif
    {
        int on, bad;
        netlog_summary(&on, &bad);
        cJSON_AddNumberToObject(json, "logOn", on);
        cJSON_AddNumberToObject(json, "logBad", bad);
    }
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

static const char *const HW_UART_EXTRA[3] = {"Role", "RstPlr", "BslPlr"}; // radio role, active level of RST / BSL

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
    cJSON_AddNumberToObject(o, "ethHost", c->eth.spiHost);
    cJSON_AddNumberToObject(o, "ethMhz", c->eth.spiMhz);
    cJSON_AddNumberToObject(o, "mistBtnPlr", c->mist.btnPlr);
    cJSON_AddNumberToObject(o, "mistLedPwrPlr", c->mist.ledPwrPlr);
    cJSON_AddNumberToObject(o, "mistLedModePlr", c->mist.ledModePlr);
    cJSON_AddNumberToObject(o, "mistLed3Plr", c->mist.led3Plr);
    cJSON_AddNumberToObject(o, "mistLedRgb", c->mist.ledRgb);
    cJSON_AddNumberToObject(o, "mistUartSelPlr", c->mist.uartSelPlr);
    cJSON_AddNumberToObject(o, "irTxPlr", c->mist.irTxPlr);
    cJSON_AddNumberToObject(o, "irRxPlr", c->mist.irRxPlr);
    cJSON_AddNumberToObject(o, "tempOffset", (int8_t)c->tempOffset);
    ThisConfigStruct *pc = (ThisConfigStruct *)c; // only read here
    gpio_num_t *pin;
    const char *id;
    for (int i = 0; (id = pins_form_field(pc, i, &pin)); i++)
        cJSON_AddNumberToObject(o, id, *pin);
    const UartConfig *u[2] = {&c->uart1, &c->uart2};
    char key[16];
    for (int i = 0; i < 2; i++)
    {
        const int extra[] = {u[i]->uartRole, u[i]->rstPlr, u[i]->bslPlr};
        for (int k = 0; k < 3; k++)
        {
            snprintf(key, sizeof(key), "%duart%s", i + 1, HW_UART_EXTRA[k]);
            cJSON_AddNumberToObject(o, key, extra[k]);
        }
    }
    cJSON_AddItemToObject(o, "hwCand", board_candidates());
    return o;
}

static const char *s_form_bad; // first form key with a bad value (hw_from_form)
static char s_form_bad_key[16];

static bool form_int(const cJSON *f, const char *key, int *out)
{
    const cJSON *it = cJSON_GetObjectItem(f, key);
    if (!cJSON_IsString(it) || it->valuestring[0] == '\0')
    {
        return false;
    }
    char *end;
    long l = strtol(it->valuestring, &end, 10);
    if (*end || l < -128 || l > 1000000)
    {
        strlcpy(s_form_bad_key, key, sizeof(s_form_bad_key)); // the caller reuses its key buffer
        s_form_bad = s_form_bad_key; // a number the save would silently drop: the form gets a 400 instead of "ok"
        return false;
    }
    *out = (int)l;
    return true;
}

#define FORM_SET(key, field)     \
    if (form_int(f, key, &v))    \
    {                            \
        field = v;               \
    }

// NULL = ok, else the first key whose value was not taken (not a number, out of range, unknown name)
static const char *hw_from_form(ThisConfigStruct *c, const cJSON *f)
{
    int v;
    const cJSON *it;
    s_form_bad = NULL;
    if (cJSON_IsString(it = cJSON_GetObjectItem(f, "boardName")) && it->valuestring[0])
        strlcpy(c->board, it->valuestring, sizeof(c->board));
    if (cJSON_IsString(it = cJSON_GetObjectItem(f, "boardVendor")))
        strlcpy(c->vendor, it->valuestring, sizeof(c->vendor));
    if (cJSON_IsString(it = cJSON_GetObjectItem(f, "boardLogo")))
        strlcpy(c->logo, it->valuestring, sizeof(c->logo));
    if (cJSON_IsString(it = cJSON_GetObjectItem(f, "boardCss")))
        strlcpy(c->css, it->valuestring, sizeof(c->css));
    if (cJSON_IsString(it = cJSON_GetObjectItem(f, "ethPhy")))
    {
        c->eth.phyType = board_phy_from_name(it->valuestring);
        if (c->eth.phyType == ETH_PHY_NONE && it->valuestring[0] && strcasecmp(it->valuestring, board_phy_name(ETH_PHY_NONE)))
            s_form_bad = "ethPhy";
    }
    if (cJSON_IsString(it = cJSON_GetObjectItem(f, "ethClk")))
    {
        c->eth.clkMode = board_clk_from_name(it->valuestring);
        if (strcmp(it->valuestring, board_clk_name(c->eth.clkMode)))
            s_form_bad = "ethClk";
    }
    FORM_SET("ethAddr", c->eth.addr);
    FORM_SET("ethHost", c->eth.spiHost);
    if (form_int(f, "ethMhz", &v))
    {
        if (v >= 1 && v <= 80) c->eth.spiMhz = v;
        else s_form_bad = "ethMhz";
    }
    FORM_SET("mistBtnPlr", c->mist.btnPlr);
    FORM_SET("mistLedPwrPlr", c->mist.ledPwrPlr);
    FORM_SET("mistLedModePlr", c->mist.ledModePlr);
    FORM_SET("mistLed3Plr", c->mist.led3Plr);
    if (form_int(f, "mistLedRgb", &v))
    {
        if (v == 0 || v == 1) c->mist.ledRgb = v;
        else s_form_bad = "mistLedRgb";
    }
    FORM_SET("mistUartSelPlr", c->mist.uartSelPlr);
    FORM_SET("irTxPlr", c->mist.irTxPlr);
    FORM_SET("irRxPlr", c->mist.irRxPlr);
    gpio_num_t *pin;
    const char *id;
    for (int i = 0; (id = pins_form_field(c, i, &pin)); i++)
        FORM_SET(id, *pin);
    pins_free_uart_sel(c);
    if (form_int(f, "tempOffset", &v))
    {
        if (v >= -127 && v <= 127) c->tempOffset = (uint8_t)(int8_t)v;
        else s_form_bad = "tempOffset";
    }
    UartConfig *u[2] = {&c->uart1, &c->uart2};
    char key[16];
    for (int i = 0; i < 2; i++)
    {
        snprintf(key, sizeof(key), "%duartRole", i + 1);
        if (form_int(f, key, &v))
        {
            if (v >= 0 && v < UART_ROLE_MAX) u[i]->uartRole = (uart_role_t)v;
            else s_form_bad = i ? "2uartRole" : "1uartRole";
        }
        snprintf(key, sizeof(key), "%duartRstPlr", i + 1);
        if (form_int(f, key, &v))
            u[i]->rstPlr = v ? 1 : 0;
        snprintf(key, sizeof(key), "%duartBslPlr", i + 1);
        if (form_int(f, key, &v))
            u[i]->bslPlr = v ? 1 : 0;
        // pins decide whether the port exists: both RX/TX set -> bridge on, otherwise UART2 off
        bool pins = u[i]->rxPin != GPIO_NUM_NC && u[i]->txPin != GPIO_NUM_NC;
        if (pins && u[i]->uartLink == OFF)
            u[i]->uartLink = LAN;
        else if (!pins && i == 1)
            u[i]->uartLink = OFF;
    }
    c->status = HW_USER;
    return s_form_bad;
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
        cJSON_AddStringToObject(json, timeZoneNameKey, systemCfg.timeZone);
        cJSON_AddBoolToObject(json, "hwBtnIs", vars.hwBtnIs);
        cJSON_AddBoolToObject(json, "hwLedUsbIs", vars.hwLedUsbIs);
        cJSON_AddBoolToObject(json, "hwLedPwrIs", vars.hwLedPwrIs);
        cJSON_AddBoolToObject(json, "hwLed3Is", vars.hwLed3Is);
        cJSON_AddNumberToObject(json, "ledRgb", per_led_rgb());
        {
            uint8_t rows[LED_EV_COUNT];
            char hex[2 * LED_EV_COUNT + 1];
            per_led_table(rows);
            led_hex_print(rows, LED_EV_COUNT, hex);
            cJSON_AddStringToObject(json, "ledTbl", hex);
            led_hex_print(led_defaults(per_led_rgb()), LED_EV_COUNT, hex);
            cJSON_AddStringToObject(json, "ledTblDef", hex);
            cJSON_AddNumberToObject(json, "ledEvs", per_led_events());
        }
        serializeAccessConfigToJson(&accessCfg, json);
        break;
    case API_PAGE_NETWORK:
        json = cJSON_CreateObject();
        serializeNetworkConfigToJson(&networkCfg, json);
        net6_status_json(json); // "ip6": addresses, gateways, DNS per interface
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
    case API_PAGE_BLE:
        json = cJSON_CreateObject();
        ble_glue_page_json(json);
        break;
#if CONFIG_XZG_IR
    case API_PAGE_IR:
        json = cJSON_CreateObject();
        ir_glue_cfg_json(json);
        break;
#endif
    case API_PAGE_UARTS:
        json = cJSON_CreateObject();
        cJSON_AddNumberToObject(json, "uart1TcpPort", hwConfig.uart1.tcpPort);
        cJSON_AddNumberToObject(json, "uart2TcpPort", hwConfig.uart2.tcpPort);
        cJSON_AddBoolToObject(json, "uart1On", uart_cfg_on(&hwConfig.uart1));
        cJSON_AddBoolToObject(json, "uart2On", uart_cfg_on(&hwConfig.uart2));
        cJSON_AddNumberToObject(json, "uart1Role", hwConfig.uart1.uartRole); // read-only here (Hardware page)
        cJSON_AddNumberToObject(json, "uart2Role", hwConfig.uart2.uartRole);
        cJSON_AddNumberToObject(json, "uart1Baud", 9600 * hwConfig.uart1.baudRate);
        cJSON_AddNumberToObject(json, "uart2Baud", 9600 * hwConfig.uart2.baudRate);
        cJSON_AddNumberToObject(json, "uart1Mode", uart_mode(&hwConfig.uart1)); // port_mode_t: 0 network, 1 USB, 2 local
        cJSON_AddNumberToObject(json, "uart2Mode", uart_mode(&hwConfig.uart2));
#if CONFIG_XZG_ZIGBEE
        cJSON_AddNumberToObject(json, "zbAvail", 1); // the UI offers the local mode only then
#endif
        break;
    case API_PAGE_TOOLS: // Device card: static chip/firmware fields (the live SSE sends only the changing ones)
        json = getRootData(false);
        break;
    case API_PAGE_ABOUT:
    case API_PAGE_SECURITY:
        json = cJSON_CreateObject();
        break;
    default:
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid page");
    }
    return send_json(req, json);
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
        if (seq != ZB_SEQ_REJOIN)
        {
            radio_info_invalidate(idx, seq == ZB_SEQ_RESET); // BSL: may get reflashed; RESET: read again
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
    case CMD_UART_ROLE: // &uart=1|2&role=0..3: persisted at once, the radio_info cache follows (UI: Hardware page)
    {
        char rb[4];
        int idx = cmd_uart_idx(query);
        if (httpd_query_key_value(query, "role", rb, sizeof(rb)) != ESP_OK || atoi(rb) < 0 ||
            atoi(rb) >= UART_ROLE_MAX)
        {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad role");
        }
        UartConfig *u = idx ? &hwConfig.uart2 : &hwConfig.uart1;
        if (uart_mode(u) == PORT_MODE_LOCAL && atoi(rb) == UART_ROLE_RAW)
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "UART is in local Zigbee mode: raw role not allowed");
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
            ESP_LOGW(TAG_web, "baud %d not 9600x: not saved", baud);
        }
        return httpd_resp_sendstr(req, "ok");
    }
    case CMD_ADAP_LAN:
    case CMD_ADAP_USB: // &uart=1|2: which UART is bridged to the USB port (default 1)
    {
        int wm = 0;
        if (atoi(val) == CMD_ADAP_USB)
        {
            char ub[8];
            wm = httpd_query_key_value(query, "uart", ub, sizeof(ub)) == ESP_OK ? atoi(ub) : 1;
            if (wm != 1 && wm != 2)
                return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "No such uart");
        }
        ThisConfigStruct hw = hwConfig; // USB on that UART (unless it is local), the other USB one back to network
        UartConfig *uu[2] = {&hw.uart1, &hw.uart2};
        for (int i = 0; i < 2; i++)
            if (uart_mode(uu[i]) != PORT_MODE_LOCAL)
                uu[i]->mode = wm == i + 1 ? PORT_MODE_USB : PORT_MODE_NET;
        const char *bad = wm && uu[wm - 1]->mode != PORT_MODE_USB ? "UART is in local Zigbee mode" : board_uart_modes_check(&hw);
        if (bad)
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, bad);
        hwConfig = hw;
        saveHwConfig(&hwConfig);
        httpd_resp_sendstr(req, "ok");
        schedule_restart();
        return ESP_OK;
    }
    case CMD_LED_ACT:
    {
        char led[8], act[8];
        if (httpd_query_key_value(query, "led", led, sizeof(led)) != ESP_OK ||
            httpd_query_key_value(query, "act", act, sizeof(act)) != ESP_OK ||
            atoi(act) < 0 || atoi(act) > LED_FLASH_3Hz)
        {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad led/act");
        }
        if (!strcmp(led, "all") && atoi(act) == LED_BLINK_5T)
        {
            per_led_find(); // Find device
        }
        else if (strcmp(led, "0") && strcmp(led, "1") && strcmp(led, "2"))
        {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad led/act");
        }
        else
        {
            per_led_set((LED_t)atoi(led), (LEDMode)atoi(act)); // RGB: LED 2 and 3 are ignored
        }
        return httpd_resp_sendstr(req, "ok");
    }
    case CMD_ESP_FAC_RES:
        ESP_LOGW(TAG_web, "factory reset");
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
        ThisConfigStruct tmp = hwConfig;
        board_apply(&tmp, b);
        const char *clash = pins_fatal(&tmp);
        if (clash) // would crash at every start
        {
            cJSON_Delete(root);
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, clash);
        }
        hwConfig = tmp;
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
    case CMD_UPD_CHECK:
    {
        // optional tag = check that release (web release list), else the latest one
        char tb[48];
        if (httpd_query_key_value(query, "tag", tb, sizeof(tb)) == ESP_OK)
        {
            if (!fwul_pick_tag_valid(tb, 40))
                return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad tag");
            fwu_check_tag(tb);
            return httpd_resp_sendstr(req, "ok");
        }
        fwu_check();
        return httpd_resp_sendstr(req, "ok");
    }
    case CMD_UPD_INSTALL:
    {
        const char *why = "";
        if (!fwu_install(&why))
        {
            httpd_resp_set_status(req, "409 Conflict");
            httpd_resp_set_type(req, HTTPD_TYPE_TEXT);
            return httpd_resp_sendstr(req, why);
        }
        return httpd_resp_sendstr(req, "ok");
    }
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
#if CONFIG_XZG_HEAPDIAG
        if (strcmp(val, "heapDiag") == 0)
            return send_json(req, heapdiag_json());
#endif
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
        if (strcmp(val, "update") == 0)
            return send_json(req, fwu_json());
        if (strcmp(val, "ble") == 0)
            return send_json(req, ble_glue_status_json());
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
            /* Stream straight from the flash table: no cJSON tree and no
             * full-size buffer (the list is ~10 KiB, #328). Zone names hold
             * only [A-Za-z0-9/_+-], so no JSON escaping is needed. */
            httpd_resp_set_type(req, "application/json");
            char buf[512];
            size_t n = 0;
            buf[n++] = '[';
            for (size_t i = 0; i < tz_count(); i++)
            {
                const char *z = tz_name(i);
                size_t zl = strlen(z);
                if (n + zl + 4 > sizeof(buf))
                {
                    if (httpd_resp_send_chunk(req, buf, n) != ESP_OK) return ESP_FAIL;
                    n = 0;
                }
                if (i) buf[n++] = ',';
                buf[n++] = '"';
                memcpy(buf + n, z, zl);
                n += zl;
                buf[n++] = '"';
            }
            buf[n++] = ']';
            if (httpd_resp_send_chunk(req, buf, n) != ESP_OK) return ESP_FAIL;
            return httpd_resp_send_chunk(req, NULL, 0);
        }
        if (strcmp(val, "logStat") == 0)
            return send_json(req, netlog_status());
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

// Unchecked checkboxes are absent from the form: default them to "0".
static void default_unchecked(cJSON *form, const char *const *checks, size_t n)
{
    for (size_t i = 0; i < n; i++)
    {
        if (!cJSON_GetObjectItem(form, checks[i]))
        {
            cJSON_AddStringToObject(form, checks[i], "0");
        }
    }
}

// Lays the form over a serialized config; checkboxes of the page absent from the form are "0" (unchecked)
static void page_overlay(cJSON *cfg, cJSON *form, const char *const *checks, size_t n)
{
    default_unchecked(form, checks, n);
    overlay_form(cfg, form);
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
    static const char *const mqtt_checks[] = {"mqttEnable", "mqttDiscovery", "mqttHomed"};
    static const char *const vpn_checks[] = {"wgEnable", "wgMakeDefault"};
    static const char *const log_checks[] = {"logStdout", "logUdpEn", "logTcpEn", "logHttpEn", "logMqttEn", "logSseEn"};
    cJSON *cfg = cJSON_CreateObject();
    const char *const *checks;
    size_t n;

    if (page == API_PAGE_MQTT)
    {
        serializeMqttConfigToJson(&mqttCfg, cfg, mqttSuffixKey);
        checks = mqtt_checks;
        n = sizeof(mqtt_checks) / sizeof(*checks);
    }
    else if (page == API_PAGE_LOGS)
    {
        serializeLogConfigToJson(&logCfg, cfg);
        checks = log_checks;
        n = sizeof(log_checks) / sizeof(*checks);
    }
    else // API_PAGE_VPN
    {
        serializeVpnConfigToJson(&vpnCfg, cfg, NULL);
        checks = vpn_checks;
        n = sizeof(vpn_checks) / sizeof(*checks);
    }
    page_overlay(cfg, form, checks, n);
    if (page == API_PAGE_MQTT)
    {
        MqttConfigStruct old, cmp;
        memcpy(&old, &mqttCfg, sizeof(old)); // memcpy (not =): padding and string tails compare too
        deserializeMqttConfigFromJson(&mqttCfg, cfg, mqttSuffixKey);
        saveMqttConfig(&mqttCfg);
        // the client starts at boot; only the discovery switches changed -> live (zigbee discovery polls mqttCfg
        // and publishes/clears its retained configs, the gateway's own configs are announced now)
        memcpy(&cmp, &mqttCfg, sizeof(cmp));
        cmp.discovery = old.discovery;
        cmp.homed = old.homed;
        *restart = memcmp(&cmp, &old, sizeof(old)) != 0;
        if (!*restart)
            mqtt_discovery_apply();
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
// *dirty: hwConfig changed in RAM, the caller writes it once
static const char *uart_ports_apply(const cJSON *form, bool *restart, bool *dirty)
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
    static const int reserved[] = {80, 443}; // web
    for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); i++)
        if (p1 == reserved[i] || p2 == reserved[i])
            return "TCP port is reserved (80, 443)";
    UartConfig *uc[2] = {&hwConfig.uart1, &hwConfig.uart2};
    // baud (uartNBaud): saved and applied at once
    for (int i = 0; i < 2; i++)
    {
        char k[12];
        snprintf(k, sizeof(k), "uart%dBaud", i + 1);
        if (!cJSON_IsString(it = cJSON_GetObjectItem(form, k)))
            continue;
        int bd = atoi(it->valuestring);
        if (bd < 1200 || bd > 2000000)
            return "Bad baud rate";
        if (bd % 9600 == 0 && bd / 9600 <= 255 && uc[i]->baudRate != bd / 9600)
        {
            uc[i]->baudRate = bd / 9600;
            *dirty = true;
            uarts_set_baud(i, bd);
        }
    }
    // port modes (uartNMode: 0 network, 1 USB, 2 local Zigbee): one check for all conflicts, restart when changed
    ThisConfigStruct hw = hwConfig;
    UartConfig *hu[2] = {&hw.uart1, &hw.uart2};
    for (int i = 0; i < 2; i++)
    {
        char k[12];
        snprintf(k, sizeof(k), "uart%dMode", i + 1);
        if (!cJSON_IsString(it = cJSON_GetObjectItem(form, k)))
            continue;
        int m = atoi(it->valuestring);
        if (m < 0 || m >= PORT_MODE_MAX)
            return "Bad UART mode";
        hu[i]->mode = (port_mode_t)m;
    }
    const char *bad = board_uart_modes_check(&hw);
    if (bad)
        return bad;
    if (hw.uart1.mode != hwConfig.uart1.mode || hw.uart2.mode != hwConfig.uart2.mode)
    {
#if CONFIG_XZG_ZIGBEE
        int zb_old = board_uart_with_mode(&hwConfig, PORT_MODE_LOCAL), zb_new = board_uart_with_mode(&hw, PORT_MODE_LOCAL);
        if (zb_new && zb_new != zb_old)
        {
            zbCfg.zbUrl[0] = '\0'; // a UART line replaces the TCP one
            if (!zbCfg.zbChannel)
                zbCfg.zbChannel = 11; // same default as /api/zigbee/config
            saveZigbeeConfig(&zbCfg);
            zb_core_forget_network(); // another radio: adopt its network (as /api/zigbee/config)
        }
#endif
        hwConfig.uart1.mode = hw.uart1.mode;
        hwConfig.uart2.mode = hw.uart2.mode;
        *dirty = true;
        *restart = true;
    }
    if (p1 != hwConfig.uart1.tcpPort || p2 != hwConfig.uart2.tcpPort)
    {
        hwConfig.uart1.tcpPort = p1;
        hwConfig.uart2.tcpPort = p2;
        *dirty = true;
        *restart = true;
    }
    return NULL;
}

// one hwCfg write per request, also when a later field is refused (an applied baud stays saved)
static const char *save_uart_ports(const cJSON *form, bool *restart)
{
    bool dirty = false;
    const char *bad = uart_ports_apply(form, restart, &dirty);
    if (dirty)
        saveHwConfig(&hwConfig);
    return bad;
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
    const char *bad = NULL; // 400 text
    settings_errs_begin();
    switch (page)
    {
    case API_PAGE_GENERAL:
    {
        // LED event table (optional; checked first: a bad one saves nothing of the page)
        uint8_t ledRows[LED_EV_COUNT];
        const cJSON *lt = cJSON_GetObjectItem(form, "ledTbl");
        const bool ledSave = lt != NULL;
        per_led_table(ledRows);
        if (ledSave && (!cJSON_IsString(lt) || led_hex_parse(lt->valuestring, ledRows) < 0))
        {
            bad = "bad LED table";
            break;
        }
        if (ledSave)
        {
            cJSON_DeleteItemFromObject(form, "ledTbl");
        }
        // renaming the device restarts it (mDNS/DHCP name, AP SSID, MQTT ids); an empty field is ignored
        const cJSON *h = cJSON_GetObjectItem(form, deviceIdKey);
        if (cJSON_IsString(h) && !h->valuestring[0])
        {
            cJSON_DeleteItemFromObject(form, deviceIdKey);
        }
        else if (cJSON_IsString(h) && strcmp(h->valuestring, systemCfg.deviceId) != 0)
        {
            restart = true;
        }
        ipu_addr_t reqIp;
        const char *accErr = access_update_from_form(form, access_req_ip(req, &reqIp) ? &reqIp : NULL);
        if (accErr)
        {
            bad = accErr;
            break;
        }
        const cJSON *gm = cJSON_GetObjectItem(form, ghMirrorKey);
        if (cJSON_IsString(gm))
        {
            char p[GHM_MAX + 16];
            // the "prefix" switch (checkbox ghMirrorPx, absent = off): "gh-proxy.com" -> "https://gh-proxy.com/", else "kkgithub.com"
            const cJSON *px = cJSON_GetObjectItem(form, "ghMirrorPx");
            const char *pv = cJSON_IsString(px) ? px->valuestring : "0";
            ghm_normalize(gm->valuestring, !strcmp(pv, "on") || !strcmp(pv, "true") || !strcmp(pv, "1"), p, sizeof(p));
            if (strlen(gm->valuestring) >= sizeof(p) || !ghm_valid(p))
            {
                bad = "GitHub mirror: a domain such as kkgithub.com, or with 'prefix' an https address such as gh-proxy.com (max 79)";
                break;
            }
            cJSON_ReplaceItemInObject(form, ghMirrorKey, cJSON_CreateString(p));
        }
        const cJSON *lg = cJSON_GetObjectItem(form, langKey);
        if (lg && !(cJSON_IsString(lg) && i18n_lang_ok(lg->valuestring)))
        {
            bad = "unknown language";
            break;
        }
        // Modules card (optional fields, sent only when changed): checked here, written after the General fields
        const char *auOn = cJSON_GetStringValue(cJSON_GetObjectItem(form, "auOn"));
        const cJSON *bleRole = cJSON_GetObjectItem(form, "bleRole");
#if CONFIG_XZG_ZIGBEE
        cJSON *zb = NULL; // the ZIGBEE page body made of zbPort/zbUrl/zbAdapter
        if (cJSON_GetObjectItem(form, "zbPort"))
        {
            zb = cJSON_CreateObject();
            serializeZigbeeConfigToJson(&zbCfg, zb);
            cJSON_AddNumberToObject(zb, "zbPort", zigbee_glue_line());
            cJSON *zf = cJSON_CreateObject();
            static const char *const zk[] = {"zbPort", "zbUrl", "zbAdapter"};
            for (size_t i = 0; i < 3; i++)
            {
                const char *v = cJSON_GetStringValue(cJSON_GetObjectItem(form, zk[i]));
                if (v)
                    cJSON_AddStringToObject(zf, zk[i], v);
            }
            page_overlay(zb, zf, NULL, 0);
            cJSON_Delete(zf);
            if ((bad = zigbee_cfg_check(zb)))
            {
                cJSON_Delete(zb);
                break;
            }
        }
#endif
        char oldLang[sizeof(systemCfg.lang)], oldGhm[sizeof(systemCfg.ghMirror)];
        strlcpy(oldLang, systemCfg.lang, sizeof(oldLang));
        strlcpy(oldGhm, systemCfg.ghMirror, sizeof(oldGhm));
        cJSON *cfg = cJSON_CreateObject();
        serializeSystemConfigToJson(&systemCfg, cfg);
        // the page names the zone field timeZoneName; unchecked checkboxes are absent from the form
        const cJSON *tz = cJSON_GetObjectItem(form, timeZoneNameKey);
        if (cJSON_IsString(tz))
        {
            cJSON_AddStringToObject(form, timeZoneKey, tz->valuestring);
        }
        static const char *const checks[] = {"disableLedPwr", "disableLedUSB", "disableLed3", "nightMode", "autoIns", "updAutoCheck"};
        page_overlay(cfg, form, checks, sizeof(checks) / sizeof(checks[0]));
        deserializeSystemConfigFromJson(&systemCfg, cfg);
        cJSON_Delete(cfg);
        saveSystemConfig(&systemCfg);
        per_apply_config();
        if (ledSave)
        {
            ledCfg.len = (uint8_t)led_cfg_encode(ledRows, per_led_rgb(), ledCfg.buf);
            saveLedConfig(&ledCfg);
            per_led_table_set(ledRows);
        }
        timesync_apply();
#if CONFIG_XZG_ZIGBEE
        zigbee_lib_apply(); // the library URL follows the GitHub mirror
#endif
        ldr_set_mirror(systemCfg.ghMirror);
        if (strcmp(oldLang, systemCfg.lang) || strcmp(oldGhm, systemCfg.ghMirror)) i18n_changed(); // (re)try the download now
        if (auOn) // the engine switch, as POST /api/automation/cfg {"on"} (live)
        {
            float lat, lon;
            au_glue_latlon(&lat, &lon);
            au_glue_cfg(!strcmp(auOn, "on") || !strcmp(auOn, "true") || !strcmp(auOn, "1"), lat, lon);
        }
#if CONFIG_XZG_ZIGBEE
        if (zb)
        {
            bool zr = false;
            bad = zigbee_cfg_save(zb, zb, &zr); // checked above: only a write error is left ("saveFailed", in the 500)
            restart |= zr;
            cJSON_Delete(zb);
            if (bad && !strcmp(bad, "saveFailed"))
                bad = NULL;
        }
#endif
        if (cJSON_IsString(bleRole)) // as the BLE page; the memory is reserved at boot
        {
            const int was = bleCfg.bleRole;
            cJSON *b = cJSON_CreateObject();
            ble_cfg_to_json(&bleCfg, b);
            cJSON_ReplaceItemInObject(b, "bleRole", cJSON_CreateNumber(atoi(bleRole->valuestring)));
            ble_cfg_from_json(&bleCfg, b);
            cJSON_Delete(b);
            saveBleConfig(&bleCfg);
            restart |= bleCfg.bleRole != was;
        }
        break;
    }
    case API_PAGE_NETWORK:
    {
        cJSON *cfg = cJSON_CreateObject();
        serializeNetworkConfigToJson(&networkCfg, cfg);
        page_overlay(cfg, form, NULL, 0);
        NetworkConfigStruct *nc = malloc(sizeof(*nc));
        const char *e6 = NULL;
        if (nc)
        {
            memcpy(nc, &networkCfg, sizeof(*nc));
            deserializeNetworkConfigFromJson(nc, cfg);
            if (!(e6 = net6_validate(nc)))
            {
                NetworkConfigStruct old;
                memcpy(&old, &networkCfg, sizeof(old)); // memcpy: padding and string tails compare too
                memcpy(&networkCfg, nc, sizeof(old));
                old.wifiPwr = nc->wifiPwr;
                restart = memcmp(&old, nc, sizeof(old)) != 0; // only the TX power changed -> live, no reboot
            }
            free(nc);
        }
        cJSON_Delete(cfg);
        if (e6 || !nc)
        {
            bad = e6 ? e6 : "no memory";
            break;
        }
        saveNetworkConfig(&networkCfg);
        wifi_apply_tx_power();
        break;
    }
    case API_PAGE_HARDWARE:
    {
        ThisConfigStruct tmp = hwConfig;
        const char *form_bad = hw_from_form(&tmp, form);
        if (cJSON_GetObjectItem(form, "check")) // the page asks after each change: nothing is saved
        {
            cJSON *res = pins_check_json(&tmp, &hwConfig);
            char *txt = cJSON_PrintUnformatted(res);
            cJSON_Delete(res);
            cJSON_Delete(form);
            settings_errs_end(); // nothing was written
            httpd_resp_set_type(req, "application/json");
            esp_err_t e = txt ? httpd_resp_sendstr(req, txt) : httpd_resp_send_500(req);
            free(txt);
            return e;
        }
        static char form_err[40];
        if (form_bad)
            snprintf(form_err, sizeof(form_err), "Bad value: %s", form_bad);
        // e.g. a local Zigbee UART set to raw / without pins, or a UART pin on the Ethernet PHY
        bad = form_bad ? form_err : board_uart_modes_check(&tmp);
        if (!bad)
            bad = pins_check(&tmp, &hwConfig);
        if (bad)
        {
            break;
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
    case API_PAGE_BLE:
    {
        cJSON *cfg = cJSON_CreateObject();
        ble_cfg_to_json(&bleCfg, cfg);
        page_overlay(cfg, form, NULL, 0);
        ble_cfg_from_json(&bleCfg, cfg);
        saveBleConfig(&bleCfg);
        cJSON_Delete(cfg);
        restart = true;
        break;
    }
#if CONFIG_XZG_IR
    case API_PAGE_IR: // applied at once
    {
        static const char *const ir_checks[] = {"irRxPub"};
        cJSON *cfg = cJSON_CreateObject();
        ir_glue_cfg_json(cfg);
        page_overlay(cfg, form, ir_checks, 1);
        const bool ok = ir_glue_cfg_save(cfg);
        cJSON_Delete(cfg);
        if (!ok)
        {
            bad = "value out of range";
            break;
        }
        break;
    }
#endif
    case API_PAGE_UARTS:
    {
        bad = save_uart_ports(form, &restart);
        if (bad)
        {
            break;
        }
        break;
    }
#if CONFIG_XZG_ZIGBEE
    case API_PAGE_ZIGBEE:
    {
        cJSON *cfg = cJSON_CreateObject();
        serializeZigbeeConfigToJson(&zbCfg, cfg);
        // virtual line (UART modes + zbUrl, as GET /api/zigbee/settings shows it): without it the form's zbPort is
        // dropped and the save keeps the old line. TCP needs a tcp://host:port zbUrl, else 400 badRequest
        cJSON_AddNumberToObject(cfg, "zbPort", zigbee_glue_line());
        page_overlay(cfg, form, NULL, 0);
        bad = zigbee_cfg_save(cfg, form, &restart);
        cJSON_Delete(cfg);
        if (bad)
        {
            break;
        }
        break;
    }
#endif
    default:
        err = ESP_ERR_NOT_SUPPORTED;
    }
    cJSON_Delete(form);
    // one exit: a failed NVS write answers 500 "saveFailed:<keys>" and does not restart (the RAM config of those
    // groups is reloaded from NVS); earlier successful writes of the same request stay
    const char *failed = settings_errs_end();
    if (failed)
    {
        char msg[112];
        snprintf(msg, sizeof(msg), "saveFailed:%s", failed);
        // the live LED state was applied from the unsaved values (General page): follow the reloaded config
        per_apply_config();
        per_led_load();
        timesync_apply(); // night mode window
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, msg);
    }
    if (bad)
    {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, bad);
    }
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
        ESP_LOGE(TAG_web, "already started");
        return ESP_ERR_INVALID_STATE;
    }
    server_data = calloc(1, sizeof(struct file_server_data));
    if (!server_data)
    {
        ESP_LOGE(TAG_web, "no mem for server data");
        return ESP_ERR_NO_MEM;
    }
    strlcpy(server_data->base_path, base_path,
            sizeof(server_data->base_path));

    file_download.user_ctx = server_data;
    api_get_uri.user_ctx = server_data;

    CHECK(access_register_public(server, &cors_options_uri));
    CHECK(access_init(server));
    CHECK(events_register(server));
    CHECK(netlog_register(server));
    CHECK(backup_register(server));
    CHECK(ldr_handoff_register(server));
    CHECK(fsapi_register(server));
    CHECK(partmgr_register(server));
    CHECK(captive_register(server)); // before the catch-all file handler
    CHECK(au_api_register(server)); // /api/automation* (before /api and /*)
    CHECK(access_register(server, &api_get_uri));
    CHECK(access_register(server, &save_params_uri));
#if CONFIG_XZG_ZIGBEE
    CHECK(zigbee_api_register(server)); // /api/zigbee/* (wildcard: before the catch-all file handler)
    CHECK(zbota_api_register(server));  // /api/zbota/* (Zigbee end-device OTA)
#endif
    CHECK(radio_scan_register(server)); // /api/radioscan/* (channel energy scan)
    CHECK(radio_ops_register(server));  // /api/radioops/* (NV erase, IEEE address)
    CHECK(radio_flash_register(server)); // /api/radiofw/* (radio firmware flashing)
    CHECK(ble_glue_register(server)); // /api/ble/* (wildcard, too)
#if CONFIG_XZG_IR
    CHECK(ir_glue_register(server)); // /api/ir/* (wildcard, too)
#endif
    CHECK(ota_register(server));
    CHECK(access_register_public(server, &file_download));

    return ESP_OK;
}
