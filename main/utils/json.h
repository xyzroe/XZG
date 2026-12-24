#ifndef JSON_H
#define JSON_H

#include "utils/common.h"

void createKeyWithSuffix(char *dest, const char *baseKey, int suffix);
const char *getStringFromJson(const cJSON *obj, const char *key, const char *defaultValue);
int getIntFromJson(const cJSON *obj, const char *key, int defaultValue);
bool getBoolFromJson(const cJSON *obj, const char *key, bool defaultValue);
void getIpFromJson(const cJSON *obj, const char *key, ip4_addr_t *ip, const char *defaultValue);

#endif // JSON_H