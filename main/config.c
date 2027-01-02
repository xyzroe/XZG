
#include "config.h"
#include "esp_rom_crc.h"
#include "board.h"
#include "const/keys.h"
#include "utils/logic.h" // wifi_pwr_norm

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
    ESP_LOGI(__func__, "NVS total %d used %d free %d", total, used, (total - used));
}

void initNVS()
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_LOGE(__func__, "NVS incompatible: downgrade and back up config");
        while (true)
        {
            vTaskDelay(1); // stop any work
        }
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

// IPv6 per interface: <p>V6Mode (number), <p>Ip6, <p>Gw6, <p>Dns6 (strings)
static void net6_cfg_to_json(cJSON *obj, const char *p, const Net6IfCfg *c)
{
    char k[16];
    snprintf(k, sizeof(k), "%sV6Mode", p);
    cJSON_AddNumberToObject(obj, k, c->mode);
    snprintf(k, sizeof(k), "%sIp6", p);
    cJSON_AddStringToObject(obj, k, c->addr);
    snprintf(k, sizeof(k), "%sGw6", p);
    cJSON_AddStringToObject(obj, k, c->gw);
    snprintf(k, sizeof(k), "%sDns6", p);
    cJSON_AddStringToObject(obj, k, c->dns);
}

static void net6_cfg_from_json(const cJSON *obj, const char *p, Net6IfCfg *c)
{
    char k[16];
    snprintf(k, sizeof(k), "%sV6Mode", p);
    const cJSON *m = cJSON_GetObjectItem(obj, k);
    c->mode = (cJSON_IsNumber(m) && m->valueint >= NET6_AUTO && m->valueint <= NET6_LLONLY) ? m->valueint : NET6_AUTO;
    snprintf(k, sizeof(k), "%sIp6", p);
    strlcpy(c->addr, getStringFromJson(obj, k, ""), sizeof(c->addr));
    snprintf(k, sizeof(k), "%sGw6", p);
    strlcpy(c->gw, getStringFromJson(obj, k, ""), sizeof(c->gw));
    snprintf(k, sizeof(k), "%sDns6", p);
    strlcpy(c->dns, getStringFromJson(obj, k, ""), sizeof(c->dns));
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
    cJSON_AddNumberToObject(obj, wifiPwrKey, config->wifiPwr);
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

    cJSON_AddStringToObject(obj, ntpServ1Key, config->ntpServ1);
    cJSON_AddStringToObject(obj, ntpServ2Key, config->ntpServ2);
    cJSON_AddBoolToObject(obj, ntpDhcpKey, config->ntpDhcp);

    cJSON_AddBoolToObject(obj, disableWebKey, config->disableWeb);
    cJSON_AddBoolToObject(obj, webAuthKey, config->webAuth);
    cJSON_AddStringToObject(obj, webUserKey, config->webUser);
    cJSON_AddStringToObject(obj, webPassKey, config->webPass);
    cJSON_AddBoolToObject(obj, fwEnabledKey, config->fwEnabled);
    cJSON_AddBoolToObject(obj, "ip6En", config->ip6En);
    cJSON_AddBoolToObject(obj, "ip6Lan", config->ip6LanOnly);
    net6_cfg_to_json(obj, "eth", &config->eth6);
    net6_cfg_to_json(obj, "wifi", &config->wifi6);
    cJSON_AddStringToObject(obj, fwIpKey, ip4addr_ntoa(&config->fwIp));
    cJSON_AddStringToObject(obj, fwMaskKey, ip4addr_ntoa(&config->fwMask));
}

void serializeSystemConfigToJson(const SystemConfigStruct *config, cJSON *obj)
{


    cJSON_AddStringToObject(obj, deviceIdKey, config->deviceId);
    cJSON_AddBoolToObject(obj, disableLedUSBKey, config->disableLedUSB);
    cJSON_AddBoolToObject(obj, disableLedPwrKey, config->disableLedPwr);
    cJSON_AddBoolToObject(obj, disableLed3Key, config->disableLed3);

    cJSON_AddStringToObject(obj, timeZoneKey, config->timeZone);

    cJSON_AddBoolToObject(obj, nmEnableKey, config->nmEnable);
    cJSON_AddStringToObject(obj, nmStartHourKey, config->nmStart);
    cJSON_AddStringToObject(obj, nmEndHourKey, config->nmEnd);
    cJSON_AddStringToObject(obj, updCheckTimeKey, config->updCheckTime);
    cJSON_AddStringToObject(obj, updCheckDayKey, config->updCheckDay);
    cJSON_AddBoolToObject(obj, updAutoInstKey, config->updAutoInst);
    cJSON_AddBoolToObject(obj, updAutoCheckKey, config->updAutoCheck);
    cJSON_AddStringToObject(obj, ghMirrorKey, config->ghMirror);
    cJSON_AddStringToObject(obj, langKey, config->lang);
}

#define KEY(k) formatKey(k, suffix, keyBuffer, sizeof(keyBuffer))

void serializeMqttConfigToJson(const MqttConfigStruct *config, cJSON *obj, const char *suffix)
{
    char keyBuffer[64]; // Буфер для формирования ключей

    cJSON_AddBoolToObject(obj, KEY(enableKey), config->enable);
    cJSON_AddStringToObject(obj, KEY(serverKey), config->server);
    cJSON_AddNumberToObject(obj, KEY(portKey), config->port);
    cJSON_AddStringToObject(obj, KEY(userKey), config->user);
    cJSON_AddStringToObject(obj, KEY(passKey), config->pass);
    cJSON_AddStringToObject(obj, KEY(topicKey), config->topic);
    cJSON_AddNumberToObject(obj, KEY(updateKey), config->updateInt);
    cJSON_AddBoolToObject(obj, KEY(discoveryKey), config->discovery);
    cJSON_AddBoolToObject(obj, KEY(homedKey), config->homed);
    cJSON_AddStringToObject(obj, KEY(haPrefixKey), config->haPrefix);
    cJSON_AddStringToObject(obj, KEY(homedPrefixKey), config->homedPrefix);
    cJSON_AddNumberToObject(obj, KEY(reconnectKey), config->reconnectInt);
}

void serializeVpnConfigToJson(const VpnConfigStruct *config, cJSON *obj, const char *suffix)
{

    char keyBuffer[64]; // Buffer for key formatting

    cJSON_AddBoolToObject(obj, KEY(wgEnableKey), config->wgEnable);
    cJSON_AddStringToObject(obj, KEY(wgLocalIPKey), ip4addr_ntoa(&config->wgLocalIP));
    cJSON_AddStringToObject(obj, KEY(wgLocalSubnetKey), ip4addr_ntoa(&config->wgLocalSubnet));
    cJSON_AddNumberToObject(obj, KEY(wgLocalPortKey), config->wgLocalPort);
    cJSON_AddStringToObject(obj, KEY(wgLocalGatewayKey), ip4addr_ntoa(&config->wgLocalGateway));
    cJSON_AddStringToObject(obj, KEY(wgLocalPrivKeyKey), config->wgLocalPrivKey);
    cJSON_AddStringToObject(obj, KEY(wgEndAddrKey), config->wgEndAddr);
    cJSON_AddStringToObject(obj, KEY(wgEndPubKeyKey), config->wgEndPubKey);
    cJSON_AddNumberToObject(obj, KEY(wgEndPortKey), config->wgEndPort);
    cJSON_AddStringToObject(obj, KEY(wgAllowedIPKey), ip4addr_ntoa(&config->wgAllowedIP));
    cJSON_AddStringToObject(obj, KEY(wgAllowedMaskKey), ip4addr_ntoa(&config->wgAllowedMask));
    cJSON_AddBoolToObject(obj, KEY(wgMakeDefaultKey), config->wgMakeDefault);
    cJSON_AddStringToObject(obj, KEY(wgPreSharedKeyKey), config->wgPreSharedKey);
    cJSON_AddNumberToObject(obj, KEY(wgKeepaliveKey), config->wgKeepalive);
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
    {
        const cJSON *p = cJSON_GetObjectItem(obj, wifiPwrKey); // missing (old config/backup) = driver default
        config->wifiPwr = wifi_pwr_norm(cJSON_IsNumber(p), cJSON_IsNumber(p) ? p->valueint : 0);
    }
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

    strlcpy(config->ntpServ1, getStringFromJson(obj, ntpServ1Key, NTP_SERV_1), sizeof(config->ntpServ1));
    strlcpy(config->ntpServ2, getStringFromJson(obj, ntpServ2Key, NTP_SERV_2), sizeof(config->ntpServ2));
    config->ntpDhcp = getBoolFromJson(obj, ntpDhcpKey, true);

    config->disableWeb = getBoolFromJson(obj, disableWebKey, false);
    config->webAuth = getBoolFromJson(obj, webAuthKey, false);
    strlcpy(config->webUser, getStringFromJson(obj, webUserKey, ""), sizeof(config->webUser));
    strlcpy(config->webPass, getStringFromJson(obj, webPassKey, ""), sizeof(config->webPass));
    config->fwEnabled = getBoolFromJson(obj, fwEnabledKey, false);
    getIpFromJson(obj, fwIpKey, &config->fwIp, NETWORK_ZERO);
    getIpFromJson(obj, fwMaskKey, &config->fwMask, NETWORK_MASK);
    config->ip6En = getBoolFromJson(obj, "ip6En", true);
    config->ip6LanOnly = getBoolFromJson(obj, "ip6Lan", true);
    net6_cfg_from_json(obj, "eth", &config->eth6);
    net6_cfg_from_json(obj, "wifi", &config->wifi6);
}

void deserializeSystemConfigFromJson(SystemConfigStruct *config, const cJSON *obj)
{
    strlcpy(config->deviceId, getStringFromJson(obj, deviceIdKey, ""), sizeof(config->deviceId));


    config->disableLedUSB = getBoolFromJson(obj, disableLedUSBKey, false);
    config->disableLedPwr = getBoolFromJson(obj, disableLedPwrKey, false);
    config->disableLed3 = getBoolFromJson(obj, disableLed3Key, false);

    strlcpy(config->timeZone, getStringFromJson(obj, timeZoneKey, NTP_TIME_ZONE), sizeof(config->timeZone));

    config->nmEnable = getBoolFromJson(obj, nmEnableKey, false);
    strlcpy(config->nmStart, getStringFromJson(obj, nmStartHourKey, NM_START_TIME), sizeof(config->nmStart));
    strlcpy(config->nmEnd, getStringFromJson(obj, nmEndHourKey, NM_END_TIME), sizeof(config->nmEnd));
    strlcpy(config->updCheckTime, getStringFromJson(obj, updCheckTimeKey, UPD_CHK_TIME), sizeof(config->updCheckTime));
    strlcpy(config->updCheckDay, getStringFromJson(obj, updCheckDayKey, UPD_CHK_DAY), sizeof(config->updCheckDay));
    config->updAutoInst = getBoolFromJson(obj, updAutoInstKey, false);
    config->updAutoCheck = getBoolFromJson(obj, updAutoCheckKey, false);
    strlcpy(config->ghMirror, getStringFromJson(obj, ghMirrorKey, ""), sizeof(config->ghMirror));
    if (!ghm_valid(config->ghMirror)) config->ghMirror[0] = '\0'; // the API refuses it first (api.c)
    strlcpy(config->lang, getStringFromJson(obj, langKey, "en"), sizeof(config->lang));
    if (!i18n_lang_ok(config->lang)) strlcpy(config->lang, "en", sizeof(config->lang));
}

void deserializeMqttConfigFromJson(MqttConfigStruct *config, const cJSON *obj, const char *suffix)
{
    char keyBuffer[64];
    config->enable = getBoolFromJson(obj, KEY(enableKey), false);
    strlcpy(config->server, getStringFromJson(obj, KEY(serverKey), ""), sizeof(config->server));
    config->port = getIntFromJson(obj, KEY(portKey), 1883);
    strlcpy(config->user, getStringFromJson(obj, KEY(userKey), ""), sizeof(config->user));
    strlcpy(config->pass, getStringFromJson(obj, KEY(passKey), ""), sizeof(config->pass));
    strlcpy(config->topic, getStringFromJson(obj, KEY(topicKey), "XZG"), sizeof(config->topic));
    config->updateInt = getIntFromJson(obj, KEY(updateKey), 60);
    config->discovery = getBoolFromJson(obj, KEY(discoveryKey), true);
    config->homed = getBoolFromJson(obj, KEY(homedKey), false);
    strlcpy(config->haPrefix, getStringFromJson(obj, KEY(haPrefixKey), "homeassistant"), sizeof(config->haPrefix));
    strlcpy(config->homedPrefix, getStringFromJson(obj, KEY(homedPrefixKey), "homed"), sizeof(config->homedPrefix));
    config->reconnectInt = getIntFromJson(obj, KEY(reconnectKey), 15);
}

#undef KEY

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

// SAVE_FAIL_START (host test cuts this function out: tools/test/settings_save_test.sh)
esp_err_t saveJsonToNvs(const char *key, const cJSON *json)
{
    char *str = cJSON_PrintUnformatted(json);
    esp_err_t err = str ? ESP_OK : ESP_ERR_NO_MEM;
    size_t len = str ? strlen(str) + 1 : 0;
    uint32_t crc = 0;
    nvs_handle_t h;
    if (str)
    {
        ESP_LOGI(__func__, "save %s: %s", key, str);
        crc = esp_rom_crc32_le(0, (const uint8_t *)str, len);
        err = nvs_open("storage", NVS_READWRITE, &h);
    }
    if (str && err == ESP_OK)
    {
        err = nvs_set_blob(h, key, str, len);
        if (err == ESP_OK)
            err = nvs_commit(h);
        free(str); // before the read-back: its block is reused, the peak heap stays the same
        str = NULL;
        size_t rlen = 0;
        if (err == ESP_OK)
            err = nvs_get_blob(h, key, NULL, &rlen);
        if (err == ESP_OK && rlen != len)
            err = ESP_ERR_INVALID_SIZE;
        char *rd = err == ESP_OK ? malloc(rlen) : NULL;
        if (err == ESP_OK && !rd)
            ESP_LOGW(__func__, "%s: no memory for the read-back, length checked only", key);
        if (rd)
        {
            err = nvs_get_blob(h, key, rd, &rlen);
            if (err == ESP_OK && esp_rom_crc32_le(0, (const uint8_t *)rd, rlen) != crc)
                err = ESP_ERR_INVALID_CRC;
            free(rd);
        }
        nvs_close(h);
    }
    free(str);
    if (err != ESP_OK)
    {
        ESP_LOGE(__func__, "save %s failed: %s", key, esp_err_to_name(err));
        settings_err_note(key);
    }
    return err;
}
// SAVE_FAIL_END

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
            ESP_LOGI(__func__, "load %s: %s", key, jsonString);
        }
        free(jsonString);
    }
    else
    {
        ESP_LOGW(__func__, "%s not in NVS (%s)", key, esp_err_to_name(err));
    }
    nvs_close(preferences);
    return json;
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
