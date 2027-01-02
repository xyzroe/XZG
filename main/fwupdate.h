#ifndef FWUPDATE_H
#define FWUPDATE_H

#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"

// GitHub firmware/filesystem updater. Design + contract: docs/OTA_UPDATE.md

typedef enum
{
    FWU_IDLE,
    FWU_CHECKING,
    FWU_DOWNLOADING_FW,
    FWU_DOWNLOADING_FS,
    FWU_DOWNLOADING_LOADER, // loader image and its TLS roots
    FWU_REBOOTING,
    FWU_ERROR
} fwu_state_t;

typedef struct
{
    fwu_state_t state;
    uint8_t progress;   // 0..100 of the current phase
    bool available;     // a release newer than the running build exists
    bool fsStale;       // /fs_data/fsrev.txt != XZG_FS_REV
    uint32_t checked;   // unix time of the last successful check, 0 = never
    char latest[40];    // manifest "version"
    char tag[40];
    char url[128];
    char notes[208];
    char error[80];     // last error, "" = none
} fwu_status_t;

void fwu_init(void);                       // from app_main, after the web server: starts the worker task
bool fwu_boot_tls_pending(void);           // boot gate (#327): a boot TLS job has not had its first attempt yet
void fwu_check(void);                      // async check now (latest release)
void fwu_check_tag(const char *tag);       // async check of that release (any tag; installable = differs from the running build)
// async install of the available release: restarts into the loader, which installs it; false + *why (static string) when refused
bool fwu_install(const char **why);
void fwu_status(fwu_status_t *out);
bool fwu_downloading(void);               // plain read without the lock (LED task): an image is being downloaded/written
cJSON *fwu_json(void);                     // GET /api?param=update, caller frees
const char *fwu_state_name(fwu_state_t s);
void fwu_fs_rev_reload(void); // re-read fsrev.txt (after a web FS write)
const char *fwu_fs_rev(void); // revision of the installed web FS (fs_data/fsrev.txt), "" when unknown
// called from the updater task on every visible change (state/progress/availability); keep it short, no blocking
void fwu_set_listener(void (*cb)(void));
void fwu_mark_valid_if_pending(void);      // rollback: mark the running app valid (internal timer, safe to call twice)

void fwu_add_root(cJSON *json);            // root JSON: updAvail, updLatest, updState, updProgress, fsStale

#endif
