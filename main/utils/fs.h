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
void deleteFile(const char *fileName);
void get_fs_info(unsigned int *totalFs, unsigned int *usedFs);

// persist partition (label "persist", subtype 0x41, LittleFS at /persist). NEVER formatted unless it is blank (all 0xFF).
typedef enum { PERSIST_MISSING = 0, PERSIST_OK, PERSIST_CORRUPT } persist_state_t;
esp_err_t mount_persist(void);                  // once at start, after mount_storage(); sets the state, never aborts
persist_state_t persist_state(void);
const char *persist_state_str(void);            // "ok" | "missing" | "corrupt"
void get_persist_info(unsigned int *totalKb, unsigned int *usedKb); // both 0 when not mounted
const char *persist_zb_root(void);              // Zigbee DB directory: /persist/zb, or /fs_data/zb as a fallback when persist is not usable
size_t persist_free_bytes(void);                // free bytes of the filesystem that holds persist_zb_root()
size_t persist_total_bytes(void);               // size of that filesystem

#endif /* FS_H_ */