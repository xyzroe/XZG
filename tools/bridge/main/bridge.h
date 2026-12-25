// Shared bridge status (bridge_main.c writes, web.c renders).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "bridge_sm.h"
#include "../../../main/ldr_proto.h"

/* Test build = release server with plain http (XZG_RELEASE_BASE). Only there: plain http and another manifest URL at run time. */
#define BR_TEST_BUILD (!__builtin_strncmp(XZG_RELEASE_BASE, "http://", 7))

struct br_status {
    volatile enum br_st st;
    volatile enum br_st at;        /* last step before st became terminal: where it stopped */
    volatile int countdown;        /* seconds left, -1 = not counting */
    volatile bool cancel;          /* POST /cancel */
    volatile bool can_retry, retry;/* the bridge waits for POST /retry */
    volatile bool legacy_ok;
    bool dry;
    bool solo;                     /* single-core chip and no release for it: refused, the page says why and offers the way back */
    char msg[200];                 /* last event / error */
    volatile bool err;             /* msg is an error, the step is repeated */
    char last_err[200];            /* stays when the repetition goes on */
    struct {                       /* what check_release() found out, for the page only; valid once layout_mb != 0 */
        const char *src;           /* old table, NULL = already the new one */
        uint32_t slot, size, loader;
        uint8_t flash_mb, layout_mb;
        bool copy, files;          /* bridge is copied to app0 first; all files are on the server */
        int diff, nvs;             /* bootloader sectors that differ, free NVS entries; -1 = not known */
    } facts;
    char plan[200];
    char manifest_url[257];
    char version[48];
    char *imported;                /* masked JSON summary (malloc) */
    char log[2000];                /* messages since the start with the uptime, newest last; for boards without a serial port */
};
extern struct br_status g_br;

#define BR_WARN_EN "DO NOT POWER OFF for 3 minutes. Power loss during the next step can brick the device (USB reflash needed)."
#define BR_WARN_RU "НЕ ВЫКЛЮЧАЙТЕ ПИТАНИЕ 3 минуты. Потеря питания на следующем шаге может окирпичить устройство (понадобится прошивка по USB)."

void web_start(void);
