// LOADER profile: permanent factory loader that installs and starts app0. Contract: docs/PARTITIONS.md, main/ldr_proto.h.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "esp_err.h"
#include "esp_partition.h"
#include "../../../main/ldr_proto.h"
#include "../../../main/xzg_parts.h"

/* page -> main task. AUTO: something was uploaded, start the app if it is complete */
enum { LDR_REQ_NONE = 0, LDR_REQ_BOOT, LDR_REQ_RETRY, LDR_REQ_LAST, LDR_REQ_LATEST, LDR_REQ_RESTART, LDR_REQ_AUTO };

typedef int (*ldr_read_cb)(void *ctx, uint8_t *buf, int max);   /* >0 bytes, 0 EOF, <0 error */

struct ldr_status {
    char msg[LDR_MSG_MAX];
    char tok[LDR_TOKEN_LEN + 2];   /* "" = POST needs no token */
    char variant[24];              /* "esp32s3-8mb", chip + installed table */
    volatile uint32_t done, total;
    bool busy;                     /* ldr_claim() / ldr_release() */
    volatile bool recovery, failed, app, fs, last;
    volatile uint8_t op;           /* pending command */
    volatile char ph;              /* d download, w write (upload), c verify, o done, 0 idle */
    volatile int req;
};
extern struct ldr_status g_ldr;

void ldr_msg(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* loader_install.c. Writers need the claim: page and download run in different tasks. */
bool ldr_claim(void);
void ldr_release(void);
const esp_partition_t *ldr_app_part(void);
const esp_partition_t *ldr_fs_part(void);
/* app image -> app0: header check before the erase, SHA-256 if sha != NULL, image verify. ESP_ERR_INVALID_CRC = other SHA */
esp_err_t ldr_install(ldr_read_cb cb, void *ctx, uint32_t size, const uint8_t *sha, char *err, int errlen);
/* web FS image -> littlefs (exactly the partition size); superblocks last, so a cut leaves "filesystem missing" */
esp_err_t ldr_install_fs(ldr_read_cb cb, void *ctx, uint32_t size, const uint8_t *sha, char *err, int errlen);
bool ldr_fs_ok(void);   /* complete web FS present; updates g_ldr.fs */
bool ldr_app_is(uint32_t size, const uint8_t sha[32]);

/* loader_main.c: the file came through the page, so it is no release: ends the pending command, drops cand_* */
void ldr_uploaded(bool fs);
void ldr_web_start(void);
