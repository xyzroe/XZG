#ifndef FS_H_
#define FS_H_

#include "common.h"
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_err.h"
#include "esp_littlefs.h"
#include "nvs_flash.h"
#include "nvs.h"

esp_err_t mount_storage(const char *base_path);
void writeJSONtoFile(char fileName, char *json_data);
void deleteFile(const char *fileName);
void get_fs_info(unsigned int *totalFs, unsigned int *usedFs);

#endif /* FS_H_ */