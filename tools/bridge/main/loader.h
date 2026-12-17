// LOADER profile (plan v3 §2/§3/§6): permanent factory loader that installs/boots ota_0.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define LDR_PROTO 1
enum { LDR_OP_NONE = 0, LDR_OP_APP_URL = 1, LDR_OP_APP_UPLOAD = 2 };
enum { LDR_REQ_NONE = 0, LDR_REQ_BOOT, LDR_REQ_REINSTALL, LDR_REQ_RESTART, LDR_REQ_AUTO };

typedef int (*ldr_read_cb)(void *ctx, uint8_t *buf, int max);   /* >0 bytes, 0 EOF, <0 error */

struct ldr_status {
    char msg[96];
    volatile uint32_t done, total;
    volatile bool busy, recovery, failed, app, fs;
    volatile char ph;   /* d download, w write (upload), c verify, o done, 0 idle */
    volatile int req;
};
extern struct ldr_status g_ldr;

void ldr_msg(const char *fmt, ...);
/* streams an app image into ota_0 (header check, SHA-256 if sha != NULL, esp_ota_end verify) */
esp_err_t ldr_install(ldr_read_cb cb, void *ctx, uint32_t size, const uint8_t *sha, char *err, int errlen);
void ldr_web_start(void);
/* littlefs present: superblock magic "littlefs" at offset 8 of block 0 or 1 (4 KB blocks); updates g_ldr.fs */
bool ldr_fs_ok(void);
