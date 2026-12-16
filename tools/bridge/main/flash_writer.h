// ESP-only flash writer for the migration bridge. Non-destructive staging uses esp_flash_*; the destructive part
// (overlap copy, table, bootloader, otadata) is one IRAM finisher using ROM esp_rom_spiflash_* with caches off.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "flash_plan.h"

/* stream source (WP3 network part): returns bytes read (>0), 0 = EOF, <0 = error */
typedef int (*fw_read_cb)(void *ctx, uint8_t *buf, size_t max);

/* running slot, 4 MB flash, table at 0x8000 == legacy A (structure + MD5). No writes. */
esp_err_t fw_precheck(uint32_t *running_slot, uint32_t *bridge_size);
/* journal: read last record / append one (erases + compacts the sector when full; never called from the finisher) */
esp_err_t fw_journal_read(struct fp_jrec *last, int *next_idx);
esp_err_t fw_journal_append(const struct fp_jrec *r);
/* stream the image per plan: per sector erase, write, read back + memcmp; SHA-256 over the stream must equal
   expect_sha (if non-NULL) and the image's own appended SHA-256 check is left to the caller (esp_image_verify after).
   out_crc = CRC32 (esp_rom_crc32_le, init 0) of the image bytes read back from flash in image order. */
esp_err_t fw_stage(const struct fp_plan *p, fw_read_cb cb, void *ctx, const uint8_t expect_sha[32], uint32_t *out_crc);
/* CRC32 of the staged image read back from dest/scratch (resume check) */
esp_err_t fw_staged_crc(const struct fp_plan *p, uint32_t *out_crc);
/* self-copy (app1 bridge, after the countdown): SHA-256 of the running bridge extent (orig_slot) vs app0 */
esp_err_t fw_selfcopy_check(const struct fp_plan *p, bool *equal);
/* copy the running bridge extent (p->bridge_extent, 4 KB rounded) from 0x150000 to app0 0x10000: per sector erase,
   write, read-back memcmp, then SHA-256 of both extents compared. Skips the write when app0 already equals the bridge
   (idempotent redo after a power loss). Task context, esp_flash, caches on. Does NOT touch otadata. */
esp_err_t fw_selfcopy_to_app0(const struct fp_plan *p);
/* otadata: select ota slot (0/1) of the CURRENT table with `state`; both sectors stay valid (new + previous). */
esp_err_t fw_otadata_select(int slot, uint32_t state);
/* standalone writers (esp_flash; used by tests/tools, NOT by the migration which uses the finisher) */
esp_err_t fw_table_write(const uint8_t tbl[FP_TABLE_LEN]);
esp_err_t fw_bootloader_write(const uint8_t *bl, size_t len);
/* validates an embedded bootloader image: magic 0xE9, chip id == this chip, len <= 0x7000 */
esp_err_t fw_bootloader_check(const uint8_t *bl, size_t len);

/* Runs the plan's finisher steps (COPIED, TABLE, BOOTLOADER, DONE) starting after `from` (journal state).
   new_table: FP_TABLE_LEN bytes (MD5 verified by the caller), bl/bl_len: new bootloader. Does not return on success
   (software reset). Returns an error with caches re-enabled if a step failed and was rolled back. */
esp_err_t fw_finish(const struct fp_plan *p, enum fp_state from, uint32_t staged_crc, const uint8_t *new_table,
                    const uint8_t *bl, size_t bl_len);
