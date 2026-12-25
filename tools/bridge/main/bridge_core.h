// What happens on the flash and in NVS after the point of no return, without network, page or tasks. The same code runs on
// the device (bridge_main.c) and in the host simulation with a power cut at every single write (test/test_bridge_flash.c).
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "flash_plan.h"
#include "flash_writer.h"
#include "manifest.h"

struct br_core {
    enum fp_table_kind table;
    const fp_src_t *src;           /* table OLD: which one */
    enum fp_next next;
    const xzg_layout_t *lay;       /* target; decided before the point of no return, then kept in the journal */
    uint32_t phys;                 /* flash size from the chip id, 0 = unreadable */
    uint32_t slot, bridge_size;    /* slot the bridge was uploaded to (after a self-copy not the running one) */
    struct fp_jrec j;              /* last journal record */
    struct fp_plan plan;
    bool refused;                  /* loader and everything else verified, but the bootloader came back here BR_FIN_MAX times */
    bool single_core;              /* only a release with a single-core build fits (br_core_plan). Before the point of no return
                                      every function that writes fails until such a release was found */
    bool solo_ok;                  /* with single_core: it was found */
};

#define BR_FIN_MAX 3

/* Every start: reads table, journal, NVS, verifies what is in place, decides. Writes nothing. */
esp_err_t br_core_start(struct br_core *c);
/* The old firmware stays untouched, and so does otadata: a bridge that crashes or loses power before br_core_commit() is
   rolled back to the old firmware, if that one uses the rollback of IDF. Proves that the flash above the old table can be
   written; if not, lay becomes the layout of the size the old table has. */
esp_err_t br_core_prechecked(struct br_core *c);
/* Plan for this release; writes nothing. FP_OK or FP_E_*. FP_E_CORES: the release is for the other kind of chip */
int br_core_plan(struct br_core *c, const struct br_release *r);
/* The point of no return: selects the bridge in otadata for good (a power cut starts it again), then the marker in NVS
   (verified; without it nothing destructive may start) */
esp_err_t br_core_commit(struct br_core *c);
/* Bridge in app1: copy to app0 and select it. The caller restarts on ESP_OK. */
esp_err_t br_core_selfcopy(struct br_core *c);

/* Downloads f to flash address addr (via fw_install) */
typedef esp_err_t (*br_get_cb)(void *ctx, const struct br_file *f, const char *project, uint32_t addr, char *err, int errlen);
/* Loader and certs to their places (skipped when they are there already), blank areas, legacy settings erased, command for
   the loader: app and web FS of the same release. Repeatable at any point. */
esp_err_t br_core_stage(struct br_core *c, const struct br_release *r, const char *app_url, const char *fs_url, br_get_cb get, void *ctx,
                        char *err, int errlen);
/* Verifies all of it again, then bootloader, table, otadata, reset. Returns only on failure. */
enum fw_fin br_core_finish(struct br_core *c, const uint8_t *table, const uint8_t *bl, size_t bl_len);

/* After `refused`: the loader is downloaded again and gets another BR_FIN_MAX starts */
esp_err_t br_core_retry(struct br_core *c);
bool br_core_loader_is(const struct br_core *c, const struct br_file *f);   /* this file is what is installed */
/* No NVS or br_core_start() failed: 1 = the old firmware is gone according to table and journal */
bool br_core_past_blind(void);
/* No NVS: start the loader if table and image are good. Does not return on success. */
void br_core_loader_blind(void);

int br_core_legacy_settings(void); /* 1 = the old settings are still there (layout A only) */
int br_core_erase_legacy(void);    /* legacy_import.c on the device, simulated on the host; 0 = ok */
