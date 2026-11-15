
#include "json.h"

void createKeyWithSuffix(char *dest, const char *baseKey, int suffix)
{
    size_t baseLen = strlen(baseKey);

    strncpy(dest, baseKey, 4);
    dest[4] = '\0';

    char suffixStr[5];
    snprintf(suffixStr, sizeof(suffixStr), "_%d_", suffix);

    strcat(dest, suffixStr);
    strcat(dest, baseKey + 4);
}

const char *getStringFromJson(const cJSON *obj, const char *key, const char *defaultValue)
{
    const cJSON *item = cJSON_GetObjectItem(obj, key);
    return cJSON_IsString(item) ? item->valuestring : defaultValue;
}

int getIntFromJson(const cJSON *obj, const char *key, int defaultValue)
{
    const cJSON *item = cJSON_GetObjectItem(obj, key);
    return cJSON_IsNumber(item) ? item->valueint : defaultValue;
}

bool getBoolFromJson(const cJSON *obj, const char *key, bool defaultValue)
{
    const cJSON *item = cJSON_GetObjectItem(obj, key);
    if (cJSON_IsBool(item))
    {
        return cJSON_IsTrue(item);
    }
    return cJSON_IsNumber(item) ? item->valueint != 0 : defaultValue;
}

void getIpFromJson(const cJSON *obj, const char *key, ip4_addr_t *ip, const char *defaultValue)
{
    const cJSON *item = cJSON_GetObjectItem(obj, key);
    if (!cJSON_IsString(item) || !ip4addr_aton(item->valuestring, ip))
    {
        ip4addr_aton(defaultValue, ip);
    }
}