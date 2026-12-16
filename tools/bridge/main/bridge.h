// Shared bridge status (bridge_main.c writes, web.c renders).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "bridge_sm.h"

struct br_status {
    volatile enum br_st st;
    volatile int countdown;        /* seconds left, -1 = not counting */
    volatile bool cancel;          /* POST /cancel */
    volatile bool legacy_ok;
    bool dry;
    char msg[160];                 /* last event / error */
    char plan[200];
    char manifest_url[256];
    char version[48];
    char *imported;                /* masked JSON summary (malloc) */
    bool recovery;                 /* post-rollback recovery mode (main firmware failed to start twice) */
    volatile int req;              /* enum br_rec_req from the recovery page */
    volatile bool busy;            /* recovery reinstall running */
};
extern struct br_status g_br;

#define BR_WARN_EN "DO NOT POWER OFF for 3 minutes. Power loss during the next step can brick the device (USB reflash needed)."
#define BR_WARN_RU "НЕ ВЫКЛЮЧАЙТЕ ПИТАНИЕ 3 минуты. Потеря питания на следующем шаге может окирпичить устройство (понадобится прошивка по USB)."

void web_start(void);
