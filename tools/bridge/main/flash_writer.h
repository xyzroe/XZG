// ESP-only flash writer for the migration bridge (host test on an emulated flash: test/test_bridge_flash.c). Everything that
// a power cut may interrupt freely uses esp_flash_*; bootloader, table and otadata are written by one IRAM finisher using ROM
// esp_rom_spiflash_* with caches off.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "flash_plan.h"

typedef int (*fw_read_cb)(void *ctx, uint8_t *buf, size_t max);   /* bytes read (> 0), 0 = EOF, < 0 = error */

/* Layout for this chip, read only: flash id, checked against address wrap-around. Lifts the size limit of the driver.
   want_mb != 0: the layout was decided earlier, only lift the limit. phys: size from the flash id (0 = unreadable). */
const xzg_layout_t *fw_layout(uint32_t want_mb, uint32_t *phys);
/* Erase + write + read back one sector at both ends of the new area above what the old table uses, after a check that
   they are no mirror of a lower address. ESP_OK if the old table covers the
   whole flash already. */
esp_err_t fw_probe_high(const xzg_layout_t *lay);

/* structure + MD5; lay: layout of a TARGET table, src: which OLD one */
enum fp_table_kind fw_table_check(const uint8_t *tbl, const xzg_layout_t **lay, const fp_src_t **src);
/* The installed table. Has to be called first: app1 and journal of the old table are kept here for the functions below. */
enum fp_table_kind fw_table_read(const xzg_layout_t **lay);
/* From the eFuse, so a single-core build of the bridge gets it right too. On a chip with one core (ESP32-SOLO-1, S0WD) a dual-core
   build stops at the start, and there would be nothing left that runs. */
bool fw_dual_core(void);
/* The loader at this place runs on this chip: on one core only a single-core build does (record in the image, main/xzg_cores.h) */
bool fw_loader_fits(const xzg_layout_t *lay);
const fp_src_t *fw_src(void);   /* old table that is installed; layout A if there is none */
esp_err_t fw_running(uint32_t *slot, uint32_t *bridge_size);
bool fw_blank(uint32_t addr, uint32_t len);
esp_err_t fw_make_blank(uint32_t addr, uint32_t len);             /* erases only sectors that are not blank */
bool fw_sha_is(uint32_t addr, uint32_t len, const uint8_t sha[32]);

/* journal: read the last record / append one (seq is set here) */
esp_err_t fw_journal_read(struct fp_jrec *last);
esp_err_t fw_journal_append(const struct fp_jrec *r);

/* stream -> flash, per sector erase, write, read back; then SHA-256 over the flash content. ESP_ERR_INVALID_CRC = other hash */
esp_err_t fw_install(uint32_t addr, uint32_t size, fw_read_cb cb, void *ctx, const uint8_t sha[32]);
/* bridge in the old app1 -> app0, nothing written if app0 is equal already. Does not touch otadata. */
esp_err_t fw_selfcopy(uint32_t bridge_size);
/* otadata selects old slot 0/1; the other sector keeps the previous selection. No write if it is selected already. */
esp_err_t fw_otadata_select(int slot, uint32_t state);
esp_err_t fw_otadata_blank(void);
/* Complete image (buf, or flash address addr if buf is NULL): chip, revision, segments, checksum, appended SHA-256 */
esp_err_t fw_image_check(const uint8_t *buf, uint32_t addr, uint32_t max, uint32_t *len);
bool fw_other_app(uint32_t running, uint32_t bridge_size, uint32_t min_end);
/* complete bootloader image of exactly len bytes, flash size in its header == mb */
esp_err_t fw_bootloader_check(const uint8_t *bl, size_t len, uint32_t mb);

/* How many 4 KB sectors of the installed bootloader the last step would write; crc: CRC32 of the installed one over the same length.
   < 0 = read error. An IDF bootloader of the same version and configuration differs in the first and the last sector only. */
#define FW_BOOT_DIFF_MAX 3   /* more on a board with an IDF table: not the bootloader we know, and a longer time without a way back */
int fw_boot_diff(const uint8_t *bl, size_t bl_len, uint32_t *crc);

/* Bootloader, table (each only if it differs), blank otadata, reset into the loader. rec: slot, bridge_size and flash_mb for
   the journal. Returns only on failure. */
enum fw_fin {
    FW_FIN_REFUSED,    /* nothing was written */
    FW_FIN_RESTORED,   /* bootloader or table could not be written, the old content is back */
    FW_FIN_BROKEN,     /* ... and could not be written back either: does not survive a reset */
    FW_FIN_OTADATA,    /* bootloader and table are new, otadata could not be erased: starts the bridge */
};
enum fw_fin fw_finish(const xzg_layout_t *lay, const struct fp_jrec *rec, const uint8_t *new_table, const uint8_t *bl, size_t bl_len);
