
#include "config.h"
#include "board.h"
#include "const/keys.h"

nvs_handle_t preferences;

extern SysVarsStruct vars;
extern ThisConfigStruct hwConfig;
extern SystemConfigStruct systemCfg;
extern NetworkConfigStruct networkCfg;
extern VpnConfigStruct vpnCfg;
extern MqttConfigStruct mqttCfg;

void getNvsStats(int *total, int *used)
{
    nvs_stats_t nvsStats;
    nvs_get_stats(NULL, &nvsStats);

    *total = nvsStats.total_entries;
    *used = nvsStats.used_entries;
}

void printNVSFreeSpace()
{
    int total, used;
    getNvsStats(&total, &used);
    ESP_LOGI(__func__, "Total: %d, Used: %d, Free: %d", total, used, (total - used));
}

void eraseNVS()
{
#define TIMEOUT_FACTORY_RESET 10
    ESP_LOGD(__func__, "Going to erase NVS");
    for (int i = 0; i < TIMEOUT_FACTORY_RESET; i++)
    {
        ESP_LOGD(__func__, "%d seconds left..", (TIMEOUT_FACTORY_RESET - i));
        vTaskDelay(1000 / portTICK_PERIOD_MS);
    }
    ESP_LOGD(__func__, "Erasing NVS");
    ESP_ERROR_CHECK(nvs_flash_erase());
    esp_err_t ret = nvs_flash_init();
    ESP_ERROR_CHECK(ret);
    ESP_LOGD(__func__, "Complete!");
}

void initNVS()
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_LOGE(__func__, "ESP_ERR_NVS_NO_FREE_PAGES || ESP_ERR_NVS_NEW_VERSION_FOUND . DOWNGRADE and BACKUP CONFIG");
        while (true)
        {
            vTaskDelay(1); // stop any work
        }
        // eraseNVS();
    }
    ESP_ERROR_CHECK(ret);
}

static const char *formatKey(const char *key, const char *suffix, char *buffer, size_t bufferSize)
{
    char tempKey[bufferSize]; // Локальный буфер для работы с key

    // Копируем key во временный буфер
    strncpy(tempKey, key, bufferSize - 1);
    tempKey[bufferSize - 1] = '\0'; // Гарантируем завершение строки

    // Преобразуем первый символ key в заглавную букву, если это буква
    if (suffix && isalpha((unsigned char)tempKey[0]))
    {
        tempKey[0] = toupper((unsigned char)tempKey[0]);
    }

    // Формируем результирующую строку в buffer
    if (suffix)
    {
        snprintf(buffer, bufferSize, suffix, tempKey);
    }
    else
    {
        strncpy(buffer, tempKey, bufferSize - 1);
        buffer[bufferSize - 1] = '\0'; // Гарантируем завершение строки
    }

    return buffer;
}

void serializeNetworkConfigToJson(const NetworkConfigStruct *config, cJSON *obj)
{
    cJSON_AddBoolToObject(obj, wifiEnblKey, config->wifiEnable);
    cJSON_AddStringToObject(obj, wifiSsidKey, config->wifiSsid);
    cJSON_AddStringToObject(obj, wifiPassKey, config->wifiPass);
    cJSON_AddBoolToObject(obj, wifiDhcpKey, config->wifiDhcp);
    cJSON_AddStringToObject(obj, wifiIpKey, ip4addr_ntoa(&config->wifiIp));
    cJSON_AddStringToObject(obj, wifiMaskKey, ip4addr_ntoa(&config->wifiMask));
    cJSON_AddStringToObject(obj, wifiGateKey, ip4addr_ntoa(&config->wifiGate));
    cJSON_AddStringToObject(obj, wifiDns1Key, ip4addr_ntoa(&config->wifiDns1));
    cJSON_AddStringToObject(obj, wifiDns2Key, ip4addr_ntoa(&config->wifiDns2));
    // cJSON_AddNumberToObject(obj, wifiPwrKey, config->wifiPower);
    // cJSON_AddBoolToObject(obj, wifiModeKey, config->wifiMode);
    cJSON_AddNumberToObject(obj, apModeKey, config->apMode);
    cJSON_AddStringToObject(obj, apSsidKey, config->apSsid);
    cJSON_AddStringToObject(obj, apPassKey, config->apPass);
    cJSON_AddNumberToObject(obj, apChannelKey, config->apChannel);
    cJSON_AddBoolToObject(obj, ethEnblKey, config->ethEnable);
    cJSON_AddBoolToObject(obj, ethDhcpKey, config->ethDhcp);
    cJSON_AddStringToObject(obj, ethIpKey, ip4addr_ntoa(&config->ethIp));
    cJSON_AddStringToObject(obj, ethMaskKey, ip4addr_ntoa(&config->ethMask));
    cJSON_AddStringToObject(obj, ethGateKey, ip4addr_ntoa(&config->ethGate));
    cJSON_AddStringToObject(obj, ethDns1Key, ip4addr_ntoa(&config->ethDns1));
    cJSON_AddStringToObject(obj, ethDns2Key, ip4addr_ntoa(&config->ethDns2));

    cJSON_AddStringToObject(obj, hostnameKey, config->hostname);
    cJSON_AddStringToObject(obj, ntpServ1Key, config->ntpServ1);
    cJSON_AddStringToObject(obj, ntpServ2Key, config->ntpServ2);

    cJSON_AddBoolToObject(obj, disableWebKey, config->disableWeb);
    cJSON_AddBoolToObject(obj, webAuthKey, config->webAuth);
    cJSON_AddStringToObject(obj, webUserKey, config->webUser);
    cJSON_AddStringToObject(obj, webPassKey, config->webPass);
    cJSON_AddBoolToObject(obj, fwEnabledKey, config->fwEnabled);
    cJSON_AddStringToObject(obj, fwIpKey, ip4addr_ntoa(&config->fwIp));
    cJSON_AddStringToObject(obj, fwMaskKey, ip4addr_ntoa(&config->fwMask));
}

void serializeSystemConfigToJson(const SystemConfigStruct *config, cJSON *obj)
{

    // cJSON_AddNumberToObject(obj, serialSpeedKey, config->serialSpeed);
    // cJSON_AddNumberToObject(obj, socketPortKey, config->socketPort);

    cJSON_AddBoolToObject(obj, disableLedUSBKey, config->disableLedUSB);
    cJSON_AddBoolToObject(obj, disableLedPwrKey, config->disableLedPwr);
    cJSON_AddNumberToObject(obj, refreshLogsKey, config->refreshLogs);

    cJSON_AddStringToObject(obj, timeZoneKey, config->timeZone);

    cJSON_AddBoolToObject(obj, nmEnableKey, config->nmEnable);
    cJSON_AddStringToObject(obj, nmStartHourKey, config->nmStart);
    cJSON_AddStringToObject(obj, nmEndHourKey, config->nmEnd);
    cJSON_AddNumberToObject(obj, "workMode", config->workMode);
    // cJSON_AddNumberToObject(obj, zbRoleKey, config->zbRole);
    // cJSON_AddStringToObject(obj, zbFwKey, config->zbFw);
    cJSON_AddStringToObject(obj, updCheckTimeKey, config->updCheckTime);
    cJSON_AddStringToObject(obj, updCheckDayKey, config->updCheckDay);
    cJSON_AddBoolToObject(obj, updAutoInstKey, config->updAutoInst);
}

void serializeMqttConfigToJson(const MqttConfigStruct *config, cJSON *obj, const char *suffix)
{
    char keyBuffer[64]; // Буфер для формирования ключей

    cJSON_AddBoolToObject(obj, formatKey(enableKey, suffix, keyBuffer, sizeof(keyBuffer)), config->enable);
    cJSON_AddStringToObject(obj, formatKey(serverKey, suffix, keyBuffer, sizeof(keyBuffer)), config->server);
    cJSON_AddNumberToObject(obj, formatKey(portKey, suffix, keyBuffer, sizeof(keyBuffer)), config->port);
    cJSON_AddStringToObject(obj, formatKey(userKey, suffix, keyBuffer, sizeof(keyBuffer)), config->user);
    cJSON_AddStringToObject(obj, formatKey(passKey, suffix, keyBuffer, sizeof(keyBuffer)), config->pass);
    cJSON_AddStringToObject(obj, formatKey(topicKey, suffix, keyBuffer, sizeof(keyBuffer)), config->topic);
    cJSON_AddNumberToObject(obj, formatKey(updateKey, suffix, keyBuffer, sizeof(keyBuffer)), config->updateInt);
    cJSON_AddBoolToObject(obj, formatKey(discoveryKey, suffix, keyBuffer, sizeof(keyBuffer)), config->discovery);
    cJSON_AddBoolToObject(obj, formatKey(homedKey, suffix, keyBuffer, sizeof(keyBuffer)), config->homed);
    cJSON_AddStringToObject(obj, formatKey(haPrefixKey, suffix, keyBuffer, sizeof(keyBuffer)), config->haPrefix);
    cJSON_AddStringToObject(obj, formatKey(homedPrefixKey, suffix, keyBuffer, sizeof(keyBuffer)), config->homedPrefix);
    cJSON_AddNumberToObject(obj, formatKey(reconnectKey, suffix, keyBuffer, sizeof(keyBuffer)), config->reconnectInt);
}

void serializeVpnConfigToJson(const VpnConfigStruct *config, cJSON *obj, const char *suffix)
{
    /*
    cJSON_AddBoolToObject(obj, wgEnableKey, config->wgEnable);
    cJSON_AddStringToObject(obj, wgLocalIPKey, ip4addr_ntoa(&config->wgLocalIP));
    cJSON_AddStringToObject(obj, wgLocalSubnetKey, ip4addr_ntoa(&config->wgLocalSubnet));
    cJSON_AddNumberToObject(obj, wgLocalPortKey, config->wgLocalPort);
    cJSON_AddStringToObject(obj, wgLocalGatewayKey, ip4addr_ntoa(&config->wgLocalGateway));
    cJSON_AddStringToObject(obj, wgLocalPrivKeyKey, config->wgLocalPrivKey);
    cJSON_AddStringToObject(obj, wgEndAddrKey, config->wgEndAddr);
    cJSON_AddStringToObject(obj, wgEndPubKeyKey, config->wgEndPubKey);
    cJSON_AddNumberToObject(obj, wgEndPortKey, config->wgEndPort);
    cJSON_AddStringToObject(obj, wgAllowedIPKey, ip4addr_ntoa(&config->wgAllowedIP));
    cJSON_AddStringToObject(obj, wgAllowedMaskKey, ip4addr_ntoa(&config->wgAllowedMask));
    cJSON_AddBoolToObject(obj, wgMakeDefaultKey, config->wgMakeDefault);
    cJSON_AddStringToObject(obj, wgPreSharedKeyKey, config->wgPreSharedKey);
    cJSON_AddNumberToObject(obj, wgKeepaliveKey, config->wgKeepalive);
    */

    char keyBuffer[64]; // Buffer for key formatting

    cJSON_AddBoolToObject(obj, formatKey(wgEnableKey, suffix, keyBuffer, sizeof(keyBuffer)), config->wgEnable);
    cJSON_AddStringToObject(obj, formatKey(wgLocalIPKey, suffix, keyBuffer, sizeof(keyBuffer)), ip4addr_ntoa(&config->wgLocalIP));
    cJSON_AddStringToObject(obj, formatKey(wgLocalSubnetKey, suffix, keyBuffer, sizeof(keyBuffer)), ip4addr_ntoa(&config->wgLocalSubnet));
    cJSON_AddNumberToObject(obj, formatKey(wgLocalPortKey, suffix, keyBuffer, sizeof(keyBuffer)), config->wgLocalPort);
    cJSON_AddStringToObject(obj, formatKey(wgLocalGatewayKey, suffix, keyBuffer, sizeof(keyBuffer)), ip4addr_ntoa(&config->wgLocalGateway));
    cJSON_AddStringToObject(obj, formatKey(wgLocalPrivKeyKey, suffix, keyBuffer, sizeof(keyBuffer)), config->wgLocalPrivKey);
    cJSON_AddStringToObject(obj, formatKey(wgEndAddrKey, suffix, keyBuffer, sizeof(keyBuffer)), config->wgEndAddr);
    cJSON_AddStringToObject(obj, formatKey(wgEndPubKeyKey, suffix, keyBuffer, sizeof(keyBuffer)), config->wgEndPubKey);
    cJSON_AddNumberToObject(obj, formatKey(wgEndPortKey, suffix, keyBuffer, sizeof(keyBuffer)), config->wgEndPort);
    cJSON_AddStringToObject(obj, formatKey(wgAllowedIPKey, suffix, keyBuffer, sizeof(keyBuffer)), ip4addr_ntoa(&config->wgAllowedIP));
    cJSON_AddStringToObject(obj, formatKey(wgAllowedMaskKey, suffix, keyBuffer, sizeof(keyBuffer)), ip4addr_ntoa(&config->wgAllowedMask));
    cJSON_AddBoolToObject(obj, formatKey(wgMakeDefaultKey, suffix, keyBuffer, sizeof(keyBuffer)), config->wgMakeDefault);
    cJSON_AddStringToObject(obj, formatKey(wgPreSharedKeyKey, suffix, keyBuffer, sizeof(keyBuffer)), config->wgPreSharedKey);
    cJSON_AddNumberToObject(obj, formatKey(wgKeepaliveKey, suffix, keyBuffer, sizeof(keyBuffer)), config->wgKeepalive);
}

void deserializeNetworkConfigFromJson(NetworkConfigStruct *config, const cJSON *obj)
{
    config->wifiEnable = getBoolFromJson(obj, wifiEnblKey, false);
    strlcpy(config->wifiSsid, getStringFromJson(obj, wifiSsidKey, ""), sizeof(config->wifiSsid));
    strlcpy(config->wifiPass, getStringFromJson(obj, wifiPassKey, ""), sizeof(config->wifiPass));
    config->wifiDhcp = getBoolFromJson(obj, wifiDhcpKey, true);
    getIpFromJson(obj, wifiIpKey, &config->wifiIp, NETWORK_ZERO);
    getIpFromJson(obj, wifiMaskKey, &config->wifiMask, NETWORK_MASK);
    getIpFromJson(obj, wifiGateKey, &config->wifiGate, NETWORK_ZERO);
    getIpFromJson(obj, wifiDns1Key, &config->wifiDns1, DNS_SERV_1);
    getIpFromJson(obj, wifiDns2Key, &config->wifiDns2, DNS_SERV_2);
    // config->wifiPower = getIntFromJson(obj, wifiPwrKey, 0);
    // config->wifiMode = getIntFromJson(obj, wifiModeKey, 0);
    {
        const cJSON *m = cJSON_GetObjectItem(obj, apModeKey);
        config->apMode = (cJSON_IsNumber(m) && m->valueint >= 0 && m->valueint <= AP_MODE_BRIDGE) ? m->valueint : AP_MODE_FALLBACK;
        const cJSON *c = cJSON_GetObjectItem(obj, apChannelKey);
        config->apChannel = (cJSON_IsNumber(c) && c->valueint >= 1 && c->valueint <= 13) ? c->valueint : 1;
        strlcpy(config->apSsid, getStringFromJson(obj, apSsidKey, ""), sizeof(config->apSsid));
        const char *pw = getStringFromJson(obj, apPassKey, "");
        // WPA2 needs 8+ chars; anything shorter would make the AP unusable, so keep it open instead
        strlcpy(config->apPass, strlen(pw) >= 8 ? pw : "", sizeof(config->apPass));
    }
    config->ethEnable = getBoolFromJson(obj, ethEnblKey, true);
    config->ethDhcp = getBoolFromJson(obj, ethDhcpKey, true);
    getIpFromJson(obj, ethIpKey, &config->ethIp, NETWORK_ZERO);
    getIpFromJson(obj, ethMaskKey, &config->ethMask, NETWORK_MASK);
    getIpFromJson(obj, ethGateKey, &config->ethGate, NETWORK_ZERO);
    getIpFromJson(obj, ethDns1Key, &config->ethDns1, DNS_SERV_1);
    getIpFromJson(obj, ethDns2Key, &config->ethDns2, DNS_SERV_2);

    strlcpy(config->hostname, getStringFromJson(obj, hostnameKey, HOST_NAME), sizeof(config->hostname));
    strlcpy(config->ntpServ1, getStringFromJson(obj, ntpServ1Key, NTP_SERV_1), sizeof(config->ntpServ1));
    strlcpy(config->ntpServ2, getStringFromJson(obj, ntpServ2Key, NTP_SERV_2), sizeof(config->ntpServ2));

    config->disableWeb = getBoolFromJson(obj, disableWebKey, false);
    config->webAuth = getBoolFromJson(obj, webAuthKey, false);
    strlcpy(config->webUser, getStringFromJson(obj, webUserKey, ""), sizeof(config->webUser));
    strlcpy(config->webPass, getStringFromJson(obj, webPassKey, ""), sizeof(config->webPass));
    config->fwEnabled = getBoolFromJson(obj, fwEnabledKey, false);
    getIpFromJson(obj, fwIpKey, &config->fwIp, NETWORK_ZERO);
    getIpFromJson(obj, fwMaskKey, &config->fwMask, NETWORK_MASK);
}

void deserializeSystemConfigFromJson(SystemConfigStruct *config, const cJSON *obj)
{

    // config->serialSpeed = getIntFromJson(obj, serialSpeedKey, ZB_SERIAL_SPEED);
    // config->socketPort = getIntFromJson(obj, socketPortKey, ZB_TCP_PORT);

    config->disableLedUSB = getBoolFromJson(obj, disableLedUSBKey, false);
    config->disableLedPwr = getBoolFromJson(obj, disableLedPwrKey, false);
    config->refreshLogs = getIntFromJson(obj, refreshLogsKey, 0);

    strlcpy(config->timeZone, getStringFromJson(obj, timeZoneKey, NTP_TIME_ZONE), sizeof(config->timeZone));

    config->nmEnable = getBoolFromJson(obj, nmEnableKey, false);
    strlcpy(config->nmStart, getStringFromJson(obj, nmStartHourKey, NM_START_TIME), sizeof(config->nmStart));
    strlcpy(config->nmEnd, getStringFromJson(obj, nmEndHourKey, NM_END_TIME), sizeof(config->nmEnd));
    config->workMode = getIntFromJson(obj, "workMode", 0) ? 1 : 0;
    // config->zbRole = (ZB_ROLE_t)(getIntFromJson(obj, zbRoleKey, UNDEFINED));
    // strlcpy(config->zbFw, getStringFromJson(obj, zbFwKey, ""), sizeof(config->zbFw));
    strlcpy(config->updCheckTime, getStringFromJson(obj, updCheckTimeKey, UPD_CHK_TIME), sizeof(config->updCheckTime));
    strlcpy(config->updCheckDay, getStringFromJson(obj, updCheckDayKey, UPD_CHK_DAY), sizeof(config->updCheckDay));
    config->updAutoInst = getBoolFromJson(obj, updAutoInstKey, false);
}

void deserializeMqttConfigFromJson(MqttConfigStruct *config, const cJSON *obj, const char *suffix)
{
    char keyBuffer[64];
    config->enable = getBoolFromJson(obj, formatKey(enableKey, suffix, keyBuffer, sizeof(keyBuffer)), false);
    strlcpy(config->server, getStringFromJson(obj, formatKey(serverKey, suffix, keyBuffer, sizeof(keyBuffer)), ""), sizeof(config->server));
    config->port = getIntFromJson(obj, formatKey(portKey, suffix, keyBuffer, sizeof(keyBuffer)), 1883);
    strlcpy(config->user, getStringFromJson(obj, formatKey(userKey, suffix, keyBuffer, sizeof(keyBuffer)), ""), sizeof(config->user));
    strlcpy(config->pass, getStringFromJson(obj, formatKey(passKey, suffix, keyBuffer, sizeof(keyBuffer)), ""), sizeof(config->pass));
    strlcpy(config->topic, getStringFromJson(obj, formatKey(topicKey, suffix, keyBuffer, sizeof(keyBuffer)), "XZG"), sizeof(config->topic));
    config->updateInt = getIntFromJson(obj, formatKey(updateKey, suffix, keyBuffer, sizeof(keyBuffer)), 60);
    config->discovery = getBoolFromJson(obj, formatKey(discoveryKey, suffix, keyBuffer, sizeof(keyBuffer)), true);
    config->homed = getBoolFromJson(obj, formatKey(homedKey, suffix, keyBuffer, sizeof(keyBuffer)), false);
    strlcpy(config->haPrefix, getStringFromJson(obj, formatKey(haPrefixKey, suffix, keyBuffer, sizeof(keyBuffer)), "homeassistant"), sizeof(config->haPrefix));
    strlcpy(config->homedPrefix, getStringFromJson(obj, formatKey(homedPrefixKey, suffix, keyBuffer, sizeof(keyBuffer)), "homed"), sizeof(config->homedPrefix));
    config->homed = getBoolFromJson(obj, formatKey(homedKey, suffix, keyBuffer, sizeof(keyBuffer)), false);
    config->reconnectInt = getIntFromJson(obj, formatKey(reconnectKey, suffix, keyBuffer, sizeof(keyBuffer)), 15);
}

void deserializeVpnConfigFromJson(VpnConfigStruct *config, const cJSON *obj)
{
    config->wgEnable = getBoolFromJson(obj, wgEnableKey, false);
    getIpFromJson(obj, wgLocalIPKey, &config->wgLocalIP, NETWORK_ZERO);
    getIpFromJson(obj, wgLocalSubnetKey, &config->wgLocalSubnet, NETWORK_MASK);
    config->wgLocalPort = getIntFromJson(obj, wgLocalPortKey, 0);
    getIpFromJson(obj, wgLocalGatewayKey, &config->wgLocalGateway, NETWORK_ZERO);
    strlcpy(config->wgLocalPrivKey, getStringFromJson(obj, wgLocalPrivKeyKey, ""), sizeof(config->wgLocalPrivKey));
    strlcpy(config->wgEndAddr, getStringFromJson(obj, wgEndAddrKey, ""), sizeof(config->wgEndAddr));
    strlcpy(config->wgEndPubKey, getStringFromJson(obj, wgEndPubKeyKey, ""), sizeof(config->wgEndPubKey));
    config->wgEndPort = getIntFromJson(obj, wgEndPortKey, 0);
    getIpFromJson(obj, wgAllowedIPKey, &config->wgAllowedIP, NETWORK_ZERO);
    getIpFromJson(obj, wgAllowedMaskKey, &config->wgAllowedMask, NETWORK_MASK);
    config->wgMakeDefault = getBoolFromJson(obj, wgMakeDefaultKey, false);
    strlcpy(config->wgPreSharedKey, getStringFromJson(obj, wgPreSharedKeyKey, ""), sizeof(config->wgPreSharedKey));
    config->wgKeepalive = getIntFromJson(obj, wgKeepaliveKey, 25);
}

void saveJsonToNvs(const char *key, const cJSON *json)
{
    char *jsonString = cJSON_PrintUnformatted(json);
    if (jsonString == NULL)
    {
        return;
    }
    ESP_LOGI(__func__, "Save NVS key: %s, JSON: %s", key, jsonString);

    if (nvs_open("storage", NVS_READWRITE, &preferences) == ESP_OK)
    {
        esp_err_t err = nvs_set_blob(preferences, key, jsonString, strlen(jsonString) + 1);
        if (err != ESP_OK)
        {
            ESP_LOGE(__func__, "Failed to save JSON to NVS, error: %d", err);
        }
        else
        {
            nvs_commit(preferences);
        }
        nvs_close(preferences);
    }
    free(jsonString);
}

cJSON *loadJsonFromNvs(const char *key)
{
    if (nvs_open("storage", NVS_READWRITE, &preferences) != ESP_OK)
    {
        return NULL;
    }

    cJSON *json = NULL;
    size_t required_size = 0;
    esp_err_t err = nvs_get_blob(preferences, key, NULL, &required_size);
    if (err == ESP_OK && required_size > 0)
    {
        char *jsonString = (char *)malloc(required_size);
        if (jsonString && nvs_get_blob(preferences, key, jsonString, &required_size) == ESP_OK)
        {
            json = cJSON_Parse(jsonString);
            ESP_LOGI(__func__, "Loaded NVS key: %s, JSON: %s", key, jsonString);
        }
        free(jsonString);
    }
    else
    {
        ESP_LOGW(__func__, "NVS key %s not found (%s)", key, esp_err_to_name(err));
    }
    nvs_close(preferences);
    return json;
}

void saveHwConfig(const ThisConfigStruct *config)
{
    cJSON *json = cJSON_CreateObject();
    board_cfg_to_json(config, json);
    saveJsonToNvs(hwConfigKey, json);
    cJSON_Delete(json);
}

void loadHwConfig(ThisConfigStruct *config)
{
    board_cfg_defaults(config);
    cJSON *json = loadJsonFromNvs(hwConfigKey);
    if (json == NULL)
    {
        ESP_LOGW(__func__, "No hw config in NVS");
        return;
    }
    board_cfg_from_json(config, json);
    cJSON_Delete(json);
}

void saveSystemConfig(const SystemConfigStruct *config)
{
    cJSON *json = cJSON_CreateObject();
    serializeSystemConfigToJson(config, json);
    saveJsonToNvs(systemConfigKey, json);
    cJSON_Delete(json);
}

void loadSystemConfig(SystemConfigStruct *config)
{
    cJSON *json = loadJsonFromNvs(systemConfigKey);
    if (json == NULL)
    {
        json = cJSON_CreateObject();
    }
    deserializeSystemConfigFromJson(config, json);
    cJSON_Delete(json);
}

void saveNetworkConfig(const NetworkConfigStruct *config)
{
    cJSON *json = cJSON_CreateObject();
    serializeNetworkConfigToJson(config, json);
    saveJsonToNvs(networkConfigKey, json);
    cJSON_Delete(json);
}

void loadNetworkConfig(NetworkConfigStruct *config)
{
    cJSON *json = loadJsonFromNvs(networkConfigKey);
    if (json == NULL)
    {
        json = cJSON_CreateObject();
    }
    deserializeNetworkConfigFromJson(config, json);
    cJSON_Delete(json);
}

void saveMqttConfig(const MqttConfigStruct *config)
{
    cJSON *json = cJSON_CreateObject();
    serializeMqttConfigToJson(config, json, NULL);
    saveJsonToNvs(mqttConfigKey, json);
    cJSON_Delete(json);
}

void loadMqttConfig(MqttConfigStruct *config)
{
    cJSON *json = loadJsonFromNvs(mqttConfigKey);
    if (json == NULL)
    {
        json = cJSON_CreateObject();
    }
    deserializeMqttConfigFromJson(config, json, NULL);
    cJSON_Delete(json);
}

void saveVpnConfig(const VpnConfigStruct *config)
{
    cJSON *json = cJSON_CreateObject();
    serializeVpnConfigToJson(config, json, NULL);
    saveJsonToNvs(vpnConfigKey, json);
    cJSON_Delete(json);
}

void loadVpnConfig(VpnConfigStruct *config)
{
    cJSON *json = loadJsonFromNvs(vpnConfigKey);
    if (json == NULL)
    {
        json = cJSON_CreateObject();
    }
    deserializeVpnConfigFromJson(config, json);
    cJSON_Delete(json);
}

// ---------- Log sinks ----------

void serializeLogConfigToJson(const LogConfigStruct *config, cJSON *obj)
{
    cJSON_AddBoolToObject(obj, logStdoutKey, config->stdoutEn);
    cJSON_AddNumberToObject(obj, logLevelKey, config->level);
    cJSON_AddBoolToObject(obj, logUdpEnKey, config->udpEn);
    cJSON_AddStringToObject(obj, logUdpHostKey, config->udpHost);
    cJSON_AddNumberToObject(obj, logUdpPortKey, config->udpPort);
    cJSON_AddBoolToObject(obj, logTcpEnKey, config->tcpEn);
    cJSON_AddStringToObject(obj, logTcpHostKey, config->tcpHost);
    cJSON_AddNumberToObject(obj, logTcpPortKey, config->tcpPort);
    cJSON_AddBoolToObject(obj, logHttpEnKey, config->httpEn);
    cJSON_AddStringToObject(obj, logHttpUrlKey, config->httpUrl);
    cJSON_AddBoolToObject(obj, logMqttEnKey, config->mqttEn);
    cJSON_AddStringToObject(obj, logMqttTopicKey, config->mqttTopic);
    cJSON_AddBoolToObject(obj, logSseEnKey, config->sseEn);
}

static uint16_t log_port(const cJSON *obj, const char *key, int def)
{
    int v = getIntFromJson(obj, key, def);
    return (v >= 1 && v <= 65535) ? v : def;
}

void deserializeLogConfigFromJson(LogConfigStruct *config, const cJSON *obj)
{
    config->stdoutEn = getBoolFromJson(obj, logStdoutKey, true);
    int lvl = getIntFromJson(obj, logLevelKey, 3);
    config->level = (lvl >= 0 && lvl <= 5) ? lvl : 3;
    config->udpEn = getBoolFromJson(obj, logUdpEnKey, false);
    strlcpy(config->udpHost, getStringFromJson(obj, logUdpHostKey, "255.255.255.255"), sizeof(config->udpHost));
    config->udpPort = log_port(obj, logUdpPortKey, 6789);
    config->tcpEn = getBoolFromJson(obj, logTcpEnKey, false);
    strlcpy(config->tcpHost, getStringFromJson(obj, logTcpHostKey, ""), sizeof(config->tcpHost));
    config->tcpPort = log_port(obj, logTcpPortKey, 8080);
    config->httpEn = getBoolFromJson(obj, logHttpEnKey, false);
    strlcpy(config->httpUrl, getStringFromJson(obj, logHttpUrlKey, "http://host:8000"), sizeof(config->httpUrl));
    config->mqttEn = getBoolFromJson(obj, logMqttEnKey, false);
    strlcpy(config->mqttTopic, getStringFromJson(obj, logMqttTopicKey, ""), sizeof(config->mqttTopic));
    config->sseEn = getBoolFromJson(obj, logSseEnKey, false);
}

void saveLogConfig(const LogConfigStruct *config)
{
    cJSON *json = cJSON_CreateObject();
    serializeLogConfigToJson(config, json);
    saveJsonToNvs(logConfigKey, json);
    cJSON_Delete(json);
}

void loadLogConfig(LogConfigStruct *config)
{
    cJSON *json = loadJsonFromNvs(logConfigKey);
    if (json == NULL)
    {
        json = cJSON_CreateObject();
    }
    deserializeLogConfigFromJson(config, json);
    cJSON_Delete(json);
}
