#pragma once
#include "esp_err.h"
typedef struct { int type, subtype; uint32_t address, size; char label[17]; } esp_partition_t;
enum { ESP_PARTITION_TYPE_APP = 0, ESP_PARTITION_TYPE_DATA = 1, ESP_PARTITION_SUBTYPE_APP_FACTORY = 0, ESP_PARTITION_SUBTYPE_APP_OTA_0 = 0x10 };
const esp_partition_t *esp_partition_find_first(int type, int subtype, const char *label);
esp_err_t esp_partition_read(const esp_partition_t *p, size_t off, void *d, size_t n);
esp_err_t esp_partition_write(const esp_partition_t *p, size_t off, const void *s, size_t n);
esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t off, size_t n);
