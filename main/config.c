
#include "config.h"
#include "const/keys.h"

// extern BrdConfigStruct brdConfigs[BOARD_CFG_CNT];
extern EthConfig ethConfigs[ETH_CFG_CNT];
// extern UartConfig uartConfigs[UART_CFG_CNT];
// extern MistConfig mistConfigs[MIST_CFG_CNT];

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
#define TIMEOUT_FACTORY_RESET 10000
    ESP_LOGD(__func__, "Going to erase NVS");
    for (uint8_t i = 0; i < TIMEOUT_FACTORY_RESET; i++)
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

void serializeHwConfigToJson(const ThisConfigStruct *config, cJSON *obj, const char *suffix)
{
    cJSON_AddStringToObject(obj, boardKey, config->board);
    cJSON_AddNumberToObject(obj, tempOffsetKey, config->tempOffset);

    cJSON_AddNumberToObject(obj, addrKey, config->eth.addr);
    cJSON_AddNumberToObject(obj, pwrPinKey, config->eth.pwrPin);
    cJSON_AddNumberToObject(obj, mdcPinKey, config->eth.mdcPin);
    cJSON_AddNumberToObject(obj, mdiPinKey, config->eth.mdiPin);
    cJSON_AddNumberToObject(obj, phyTypeKey, config->eth.phyType);
    cJSON_AddNumberToObject(obj, clkModeKey, config->eth.clkMode);
    // cJSON_AddNumberToObject(obj, pwrAltPinKey, config->eth.pwrAltPin);

    cJSON_AddNumberToObject(obj, btnPinKey, config->mist.btnPin);
    cJSON_AddNumberToObject(obj, btnPlrKey, config->mist.btnPlr);
    cJSON_AddNumberToObject(obj, uartSelPinKey, config->mist.uartSelPin);
    cJSON_AddNumberToObject(obj, uartSelPlrKey, config->mist.uartSelPlr);
    cJSON_AddNumberToObject(obj, ledModePinKey, config->mist.ledModePin);
    cJSON_AddNumberToObject(obj, ledModePlrKey, config->mist.ledModePlr);
    cJSON_AddNumberToObject(obj, ledPwrPinKey, config->mist.ledPwrPin);
    cJSON_AddNumberToObject(obj, ledPwrPlrKey, config->mist.ledPwrPlr);

    char key[50];

    suffix = "uart1%s";
    cJSON_AddNumberToObject(obj, formatKey(TxPinKey, suffix, key, sizeof(key)), config->uart1.txPin);
    cJSON_AddNumberToObject(obj, formatKey(RxPinKey, suffix, key, sizeof(key)), config->uart1.rxPin);
    cJSON_AddNumberToObject(obj, formatKey(RstPinKey, suffix, key, sizeof(key)), config->uart1.rstPin);
    cJSON_AddNumberToObject(obj, formatKey(BslPinKey, suffix, key, sizeof(key)), config->uart1.bslPin);
    cJSON_AddNumberToObject(obj, formatKey(BaudKey, suffix, key, sizeof(key)), config->uart1.baudRate);
    cJSON_AddNumberToObject(obj, formatKey(DataBitsKey, suffix, key, sizeof(key)), config->uart1.dataBits);
    cJSON_AddNumberToObject(obj, formatKey(ParityKey, suffix, key, sizeof(key)), config->uart1.parity);
    cJSON_AddNumberToObject(obj, formatKey(StopBitsKey, suffix, key, sizeof(key)), config->uart1.stopBits);
    cJSON_AddNumberToObject(obj, formatKey(FlowCtrlKey, suffix, key, sizeof(key)), config->uart1.flowCtrl);
    cJSON_AddNumberToObject(obj, formatKey(RtsPinKey, suffix, key, sizeof(key)), config->uart1.rtsPin);
    cJSON_AddNumberToObject(obj, formatKey(CtsPinKey, suffix, key, sizeof(key)), config->uart1.ctsPin);
    cJSON_AddNumberToObject(obj, formatKey(TcpPortKey, suffix, key, sizeof(key)), config->uart1.tcpPort);
    cJSON_AddNumberToObject(obj, formatKey(LinkKey, suffix, key, sizeof(key)), config->uart1.uartLink);
    cJSON_AddNumberToObject(obj, formatKey(RoleKey, suffix, key, sizeof(key)), config->uart1.uartRole);

    suffix = "uart2%s";
    cJSON_AddNumberToObject(obj, formatKey(TxPinKey, suffix, key, sizeof(key)), config->uart2.txPin);
    cJSON_AddNumberToObject(obj, formatKey(RxPinKey, suffix, key, sizeof(key)), config->uart2.rxPin);
    cJSON_AddNumberToObject(obj, formatKey(RstPinKey, suffix, key, sizeof(key)), config->uart2.rstPin);
    cJSON_AddNumberToObject(obj, formatKey(BslPinKey, suffix, key, sizeof(key)), config->uart2.bslPin);
    cJSON_AddNumberToObject(obj, formatKey(BaudKey, suffix, key, sizeof(key)), config->uart2.baudRate);
    cJSON_AddNumberToObject(obj, formatKey(DataBitsKey, suffix, key, sizeof(key)), config->uart2.dataBits);
    cJSON_AddNumberToObject(obj, formatKey(ParityKey, suffix, key, sizeof(key)), config->uart2.parity);
    cJSON_AddNumberToObject(obj, formatKey(StopBitsKey, suffix, key, sizeof(key)), config->uart2.stopBits);
    cJSON_AddNumberToObject(obj, formatKey(FlowCtrlKey, suffix, key, sizeof(key)), config->uart2.flowCtrl);
    cJSON_AddNumberToObject(obj, formatKey(RtsPinKey, suffix, key, sizeof(key)), config->uart2.rtsPin);
    cJSON_AddNumberToObject(obj, formatKey(CtsPinKey, suffix, key, sizeof(key)), config->uart2.ctsPin);
    cJSON_AddNumberToObject(obj, formatKey(TcpPortKey, suffix, key, sizeof(key)), config->uart2.tcpPort);
    cJSON_AddNumberToObject(obj, formatKey(LinkKey, suffix, key, sizeof(key)), config->uart2.uartLink);
    cJSON_AddNumberToObject(obj, formatKey(RoleKey, suffix, key, sizeof(key)), config->uart2.uartRole);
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
    // cJSON_AddNumberToObject(obj, workModeKey, config->workMode);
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
    cJSON_AddBoolToObject(obj, hnEnableKey, config->hnEnable);
    cJSON_AddStringToObject(obj, hnJoinCodeKey, config->hnJoinCode);
    cJSON_AddStringToObject(obj, hnHostNameKey, config->hnHostName);
    cJSON_AddStringToObject(obj, hnDashUrlKey, config->hnDashUrl);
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
    cJSON_AddBoolToObject(obj, formatKey(hnEnableKey, suffix, keyBuffer, sizeof(keyBuffer)), config->hnEnable);
    cJSON_AddStringToObject(obj, formatKey(hnJoinCodeKey, suffix, keyBuffer, sizeof(keyBuffer)), config->hnJoinCode);
    cJSON_AddStringToObject(obj, formatKey(hnHostNameKey, suffix, keyBuffer, sizeof(keyBuffer)), config->hnHostName);
    cJSON_AddStringToObject(obj, formatKey(hnDashUrlKey, suffix, keyBuffer, sizeof(keyBuffer)), config->hnDashUrl);
}

void deserializeHwConfigFromJson(ThisConfigStruct *config, const cJSON *obj)
{
    strcpy(config->board, getStringFromJson(obj, boardKey, ""));
    config->tempOffset = getIntFromJson(obj, tempOffsetKey, 0);

    config->eth.addr = getIntFromJson(obj, addrKey, 0);
    config->eth.pwrPin = getIntFromJson(obj, pwrPinKey, 255);
    config->eth.mdcPin = getIntFromJson(obj, mdcPinKey, 255);
    config->eth.mdiPin = getIntFromJson(obj, mdiPinKey, 255);
    config->eth.phyType = (eth_type_t)getIntFromJson(obj, phyTypeKey, 0);
    config->eth.clkMode = (eth_clock_mode_t)getIntFromJson(obj, clkModeKey, 0);
    // config->eth.pwrAltPin = getIntFromJson(obj, pwrAltPinKey, 0);

    config->mist.btnPin = getIntFromJson(obj, btnPinKey, 255);
    config->mist.btnPlr = getIntFromJson(obj, btnPlrKey, 0);
    config->mist.uartSelPin = getIntFromJson(obj, uartSelPinKey, 255);
    config->mist.uartSelPlr = getIntFromJson(obj, uartSelPlrKey, 0);
    config->mist.ledModePin = getIntFromJson(obj, ledModePinKey, 255);
    config->mist.ledModePlr = getIntFromJson(obj, ledModePlrKey, 0);
    config->mist.ledPwrPin = getIntFromJson(obj, ledPwrPinKey, 255);
    config->mist.ledPwrPlr = getIntFromJson(obj, ledPwrPlrKey, 0);

    char key[50];

    for (int i = 1; i <= 2; i++)
    {
        UartConfig *uartConfig = (i == 1) ? &config->uart1 : &config->uart2;

        snprintf(key, sizeof(key), "%s%d", TxPinKey, i);
        uartConfig->txPin = getIntFromJson(obj, key, 255);

        snprintf(key, sizeof(key), "%s%d", RxPinKey, i);
        uartConfig->rxPin = getIntFromJson(obj, key, 255);

        snprintf(key, sizeof(key), "%s%d", RstPinKey, i);
        uartConfig->rstPin = getIntFromJson(obj, key, 255);

        snprintf(key, sizeof(key), "%s%d", BslPinKey, i);
        uartConfig->bslPin = getIntFromJson(obj, key, 255);

        snprintf(key, sizeof(key), "%s%d", BaudKey, i);
        uartConfig->baudRate = getIntFromJson(obj, key, 5);

        snprintf(key, sizeof(key), "%s%d", DataBitsKey, i);
        uartConfig->dataBits = getIntFromJson(obj, key, 1);

        snprintf(key, sizeof(key), "%s%d", ParityKey, i);
        uartConfig->parity = getIntFromJson(obj, key, 0);

        snprintf(key, sizeof(key), "%s%d", StopBitsKey, i);
        uartConfig->stopBits = getIntFromJson(obj, key, 1);

        snprintf(key, sizeof(key), "%s%d", FlowCtrlKey, i);
        uartConfig->flowCtrl = getIntFromJson(obj, key, 0);

        snprintf(key, sizeof(key), "%s%d", RtsPinKey, i);
        uartConfig->rtsPin = getIntFromJson(obj, key, 255);

        snprintf(key, sizeof(key), "%s%d", CtsPinKey, i);
        uartConfig->ctsPin = getIntFromJson(obj, key, 255);

        snprintf(key, sizeof(key), "%s%d", TcpPortKey, i);
        uartConfig->tcpPort = getIntFromJson(obj, key, 6636 + (i * 2)); // 6638, 6640

        snprintf(key, sizeof(key), "%s%d", LinkKey, i);
        if (i == 1)
        {
            uartConfig->uartLink = getIntFromJson(obj, key, LAN);
        }
        else
        {
            uartConfig->uartLink = getIntFromJson(obj, key, USB);
        }

        snprintf(key, sizeof(key), "%s%d", RoleKey, i);
        // uartConfig->uartRole = getIntFromJson(obj, key, GENERIC);
        if (i == 1)
        {
            uartConfig->uartRole = getIntFromJson(obj, key, 1); // ti cc2652
        }
        else
        {
            uartConfig->uartRole = getIntFromJson(obj, key, 0); // normal
        }
    }
}

void deserializeNetworkConfigFromJson(NetworkConfigStruct *config, const cJSON *obj)
{
    config->wifiEnable = getBoolFromJson(obj, wifiEnblKey, true);
    strcpy(config->wifiSsid, getStringFromJson(obj, wifiSsidKey, "Magic_IOT"));
    strcpy(config->wifiPass, getStringFromJson(obj, wifiPassKey, "homeles1234"));
    config->wifiDhcp = getBoolFromJson(obj, wifiDhcpKey, true);
    getIpFromJson(obj, wifiIpKey, &config->wifiIp, NETWORK_ZERO);
    getIpFromJson(obj, wifiMaskKey, &config->wifiMask, NETWORK_MASK);
    getIpFromJson(obj, wifiGateKey, &config->wifiGate, NETWORK_ZERO);
    getIpFromJson(obj, wifiDns1Key, &config->wifiDns1, DNS_SERV_1);
    getIpFromJson(obj, wifiDns2Key, &config->wifiDns2, DNS_SERV_2);
    // config->wifiPower = getIntFromJson(obj, wifiPwrKey, 0);
    // config->wifiMode = getIntFromJson(obj, wifiModeKey, 0);
    config->ethEnable = getBoolFromJson(obj, ethEnblKey, true);
    config->ethDhcp = getBoolFromJson(obj, ethDhcpKey, true);
    getIpFromJson(obj, ethIpKey, &config->ethIp, NETWORK_ZERO);
    getIpFromJson(obj, ethMaskKey, &config->ethMask, NETWORK_MASK);
    getIpFromJson(obj, ethGateKey, &config->ethGate, NETWORK_ZERO);
    getIpFromJson(obj, ethDns1Key, &config->ethDns1, DNS_SERV_1);
    getIpFromJson(obj, ethDns2Key, &config->ethDns2, DNS_SERV_2);

    strcpy(config->hostname, getStringFromJson(obj, hostnameKey, HOST_NAME));
    strcpy(config->ntpServ1, getStringFromJson(obj, ntpServ1Key, NTP_SERV_1));
    strcpy(config->ntpServ2, getStringFromJson(obj, ntpServ2Key, NTP_SERV_2));

    config->disableWeb = getBoolFromJson(obj, disableWebKey, false);
    config->webAuth = getBoolFromJson(obj, webAuthKey, false);
    strcpy(config->webUser, getStringFromJson(obj, webUserKey, ""));
    strcpy(config->webPass, getStringFromJson(obj, webPassKey, ""));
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

    strcpy(config->timeZone, getStringFromJson(obj, timeZoneKey, NTP_TIME_ZONE));

    config->nmEnable = getBoolFromJson(obj, nmEnableKey, false);
    strcpy(config->nmStart, getStringFromJson(obj, nmStartHourKey, NM_START_TIME));
    strcpy(config->nmEnd, getStringFromJson(obj, nmEndHourKey, NM_END_TIME));
    // config->workMode = (WORK_MODE_t)(getIntFromJson(obj, workModeKey, WORK_MODE_NETWORK));
    // config->zbRole = (ZB_ROLE_t)(getIntFromJson(obj, zbRoleKey, UNDEFINED));
    // strcpy(config->zbFw, getStringFromJson(obj, zbFwKey, ""));
    strcpy(config->updCheckTime, getStringFromJson(obj, updCheckTimeKey, UPD_CHK_TIME));
    strcpy(config->updCheckDay, getStringFromJson(obj, updCheckDayKey, UPD_CHK_DAY));
    config->updAutoInst = getBoolFromJson(obj, updAutoInstKey, false);
}

void deserializeMqttConfigFromJson(MqttConfigStruct *config, const cJSON *obj)
{
    config->enable = getBoolFromJson(obj, enableKey, false);
    strcpy(config->server, getStringFromJson(obj, serverKey, ""));
    config->port = getIntFromJson(obj, portKey, 1883);
    strcpy(config->user, getStringFromJson(obj, userKey, ""));
    strcpy(config->pass, getStringFromJson(obj, passKey, ""));
    strcpy(config->topic, getStringFromJson(obj, topicKey, "XZG"));
    config->updateInt = getIntFromJson(obj, updateKey, 60);
    config->discovery = getBoolFromJson(obj, discoveryKey, true);
    config->reconnectInt = getIntFromJson(obj, reconnectKey, 15);
}

void deserializeVpnConfigFromJson(VpnConfigStruct *config, const cJSON *obj)
{
    config->wgEnable = getBoolFromJson(obj, wgEnableKey, false);
    getIpFromJson(obj, wgLocalIPKey, &config->wgLocalIP, NETWORK_ZERO);
    getIpFromJson(obj, wgLocalSubnetKey, &config->wgLocalSubnet, NETWORK_MASK);
    config->wgLocalPort = getIntFromJson(obj, wgLocalPortKey, 0);
    getIpFromJson(obj, wgLocalGatewayKey, &config->wgLocalGateway, NETWORK_ZERO);
    strcpy(config->wgLocalPrivKey, getStringFromJson(obj, wgLocalPrivKeyKey, ""));
    strcpy(config->wgEndAddr, getStringFromJson(obj, wgEndAddrKey, ""));
    strcpy(config->wgEndPubKey, getStringFromJson(obj, wgEndPubKeyKey, ""));
    config->wgEndPort = getIntFromJson(obj, wgEndPortKey, 0);
    getIpFromJson(obj, wgAllowedIPKey, &config->wgAllowedIP, NETWORK_ZERO);
    getIpFromJson(obj, wgAllowedMaskKey, &config->wgAllowedMask, NETWORK_MASK);
    config->wgMakeDefault = getBoolFromJson(obj, wgMakeDefaultKey, false);
    strcpy(config->wgPreSharedKey, getStringFromJson(obj, wgPreSharedKeyKey, ""));
    config->hnEnable = getBoolFromJson(obj, hnEnableKey, false);
    strcpy(config->hnJoinCode, getStringFromJson(obj, hnJoinCodeKey, ""));
    strcpy(config->hnHostName, getStringFromJson(obj, hnHostNameKey, ""));
    strcpy(config->hnDashUrl, getStringFromJson(obj, hnDashUrlKey, ""));
}

void saveJsonToNvs(const char *key, const cJSON *json)
{
    ESP_LOGI(__func__, "Try to save NVS key: %s, JSON: %s", key, cJSON_Print(json));

    nvs_open("storage", NVS_READWRITE, &preferences);

    char *jsonString = cJSON_Print(json);
    size_t required_size = strlen(jsonString) + 1; // +1 for null terminator

    esp_err_t err = nvs_set_blob(preferences, key, jsonString, required_size);
    if (err != ESP_OK)
    {
        ESP_LOGE(__func__, "Failed to save JSON to NVS, error: %d", err);
    }
    else
    {
        nvs_commit(preferences);
    }

    free(jsonString);
    nvs_close(preferences);
}

cJSON *loadJsonFromNvs(const char *key)
{
    nvs_open("storage", NVS_READWRITE, &preferences);

    size_t required_size;
    esp_err_t err = nvs_get_blob(preferences, key, NULL, &required_size);
    if (err != ESP_OK)
    {
        ESP_LOGE(__func__, "Failed to get JSON size from NVS, error: %d", err);
        return NULL;
    }

    char *jsonString = (char *)malloc(required_size);
    err = nvs_get_blob(preferences, key, jsonString, &required_size);
    if (err != ESP_OK)
    {
        ESP_LOGE(__func__, "Failed to get JSON from NVS, error: %d", err);
        free(jsonString);
        return NULL;
    }

    cJSON *json = cJSON_Parse(jsonString);
    free(jsonString);
    nvs_close(preferences);
    ESP_LOGI(__func__, "Loaded from NVS key: %s, JSON: %s", key, cJSON_Print(json));
    return json;
}

void saveHwConfig(const ThisConfigStruct *config)
{
    cJSON *json = cJSON_CreateObject();
    serializeHwConfigToJson(config, json, NULL);
    saveJsonToNvs(hwConfigKey, json);
    cJSON_Delete(json);
}

void loadHwConfig(ThisConfigStruct *config)
{
    cJSON *json = loadJsonFromNvs(hwConfigKey);
    if (json == NULL)
    {
        ESP_LOGW(__func__, "No valid JSON found in NVS, creating default configuration");
        json = cJSON_CreateObject(); // Создаем новый объект только если JSON не найден
    }
    ESP_LOGI(__func__, "Before deserialization: %s", cJSON_Print(json));
    deserializeHwConfigFromJson(config, json);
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
    if (json != NULL)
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
    if (json != NULL)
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
    if (json != NULL)
    {
        json = cJSON_CreateObject();
    }
    deserializeMqttConfigFromJson(config, json);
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
    if (json != NULL)
    {
        json = cJSON_CreateObject();
    }
    deserializeVpnConfigFromJson(config, json);
    cJSON_Delete(json);
}

void testNVSwrite()
{

    nvs_open("storage", NVS_READWRITE, &preferences);

    const char *testString = "{\"test\": \"test\"}";
    size_t testStringSize = strlen(testString) + 1; // +1 for null terminator

    esp_err_t err = nvs_set_blob(preferences, "test", testString, testStringSize);
    if (err != ESP_OK)
    {
        ESP_LOGE(__func__, "Failed to save JSON to NVS, error: %d", err);
    }
    else
    {
        nvs_commit(preferences);
    }

    err = nvs_set_u16(preferences, "test_u16", 123);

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

// Function to print the contents of the configurations
void print_configurations()
{
    const char *LOG_TAG = "CONFIG";
    /*
    // Print BrdConfigStruct array
    for (int i = 1; i <= BOARD_CFG_CNT; i++)
    {
        ESP_LOGW(LOG_TAG, "BrdConfigStruct[%d]:", i);

        ESP_LOGI(LOG_TAG, "  board: %s; ethConfigIndex: %d; uart1configIndex: %d; uart2configIndex: %d; mistConfigIndex: %d",
                 brdConfigs[i].board, brdConfigs[i].ethConfigIndex, brdConfigs[i].uart1configIndex, brdConfigs[i].uart2configIndex, brdConfigs[i].mistConfigIndex);
    }
                 */

    // Print EthConfig array
    for (int i = 1; i <= ETH_CFG_CNT; i++)
    {
        ESP_LOGW(LOG_TAG, "EthConfig[%d]:", i);

        ESP_LOGI(LOG_TAG, "  addr: %d; pwrPin: %d; mdcPin: %d; mdiPin: %d; phyType: %d; clkMode: %d",
                 ethConfigs[i].addr, ethConfigs[i].pwrPin, ethConfigs[i].mdcPin, ethConfigs[i].mdiPin, ethConfigs[i].phyType, ethConfigs[i].clkMode);
    }

    /*
    // Print ZbConfig array
    for (int i = 1; i <= UART_CFG_CNT; i++)
    {
        ESP_LOGW(LOG_TAG, "uartConfigs[%d]:", i);

        ESP_LOGI(LOG_TAG, "  txPin: %d; rxPin: %d; rstPin: %d; bslPin: %d",
                 uartConfigs[i].txPin, uartConfigs[i].rxPin, uartConfigs[i].rstPin, uartConfigs[i].bslPin);
    }
                 */

    /*
// Print MistConfig array
for (int i = 1; i <= MIST_CFG_CNT; i++)
{
ESP_LOGW(LOG_TAG, "MistConfig[%d]:", i);

ESP_LOGI(LOG_TAG, "  btnPin: %d; btnPlr: %d; uartSelPin: %d; uartSelPlr: %d; ledModePin: %d; ledModePlr: %d; ledPwrPin: %d; ledPwrPlr: %d",
    mistConfigs[i].btnPin, mistConfigs[i].btnPlr, mistConfigs[i].uartSelPin, mistConfigs[i].uartSelPlr,
    mistConfigs[i].ledModePin, mistConfigs[i].ledModePlr, mistConfigs[i].ledPwrPin, mistConfigs[i].ledPwrPlr);
}
    */
}
