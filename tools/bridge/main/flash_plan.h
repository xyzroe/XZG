// Pure migration logic (host-testable, no ESP headers): legacy layout A or an older IDF table -> loader layout for 4, 8 or 16 MB flash.
// Steps, order and power-loss table: tools/bridge/README.md.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "../../../main/xzg_parts.h"

#define FP_SECTOR        0x1000u
#define FP_BOOT_ADDR     XZG_BOOT_OFF_ESP32   /* bootloader 0x1000..0x8000; the bridge exists for the ESP32 only */
#define FP_BOOT_MAX      0x7000u
#define FP_TABLE_ADDR    XZG_PTABLE_OFF
#define FP_TABLE_LEN     0xC00u
#define FP_OTADATA_ADDR  XZG_OTADATA_OFF      /* same in both layouts: 2 sectors */
#define FP_APP0          0x10000u             /* the same in every old table and in the new ones */
#define FP_JOURNAL_LEN   (2 * FP_SECTOR)
#define FP_BRIDGE_MAX    0x100000u            /* size gate of the image (smallest old slot: 0x140000) */

/* ---- tables the bridge can migrate from; nvs, otadata and app0 are at the same place in all of them ---- */
typedef struct {
    const char *name;
    uint8_t mb;                 /* flash size the table describes: everything above it was never used */
    uint8_t idf;                /* XZG_esp-idf: settings are in NVS `storage` already, nothing to import or to erase */
    uint32_t slot_size, app1;   /* app1 = 0: only one slot */
    uint32_t fs_off, fs_size, dump_off, dump_size;
    uint32_t journal;           /* 2 sectors in the old coredump, FP_JOURNAL_LEN; in no range the bridge writes and in no app slot */
    uint32_t ldr_off;           /* != 0: older loader table (app0, loader, persist, littlefs, coredump 0x1C000, certs); data in persist is lost */
} fp_src_t;
#define FP_SRC_N 8
extern const fp_src_t FP_SRCS[FP_SRC_N];      /* [0] = layout A */

enum fp_err { FP_OK = 0, FP_E_SLOT = -1, FP_E_SIZE = -2, FP_E_BRIDGE = -3, FP_E_OVERLAP = -4, FP_E_CORES = -5 };

/* journal states, strictly increasing. They only say how far the point of no return is behind us; what still has to be
   written is always decided from the flash itself. */
enum fp_state {
    FP_ST_NONE = 0,
    FP_ST_PRECHECKED,    /* legacy untouched */
    FP_ST_SELFCOPYING,   /* bridge in app1: copy of itself to app0 started, legacy app0 is gone */
    FP_ST_SELFCOPIED,
    FP_ST_STAGING,       /* loader and certs are being written to their final places */
    FP_ST_ARMED,         /* all verified, loader command in NVS: the finisher may run */
    FP_ST_BOOTLOADER,    /* new bootloader in place */
    FP_ST_DONE,          /* new table in place; only otadata is left to erase */
    FP_ST_COUNT
};

/* ---- flash size ---- */
/* phys: size from the flash id, 0 = unknown. alias4/alias8: the table sector reads the same at +4 MB / +8 MB, so the
   address wraps around and the chip is smaller than its id says. */
const xzg_layout_t *fp_layout_pick(uint32_t phys, int alias4, int alias8);
const xzg_layout_t *fp_layout_mb(uint32_t mb);   /* NULL = no such layout */

/* ---- plan ---- */
struct fp_range { uint32_t addr, len; };
enum { FP_R_LOADER, FP_R_CERTS, FP_R_PERSIST, FP_R_FSHEAD, FP_R_DUMPHEAD, FP_R_N };
struct fp_plan {
    const xzg_layout_t *lay;
    uint32_t orig_slot;          /* slot the bridge was uploaded to */
    uint8_t self_copy;           /* orig_slot is app1: copy the bridge to app0 first */
    uint32_t bridge_extent;      /* image size rounded up to 4 KB */
    struct fp_range w[FP_R_N];   /* written before the finisher: loader and certs filled, the rest blanked */
};
/* Fails if any range touches the bridge in app0, NVS, otadata, table or journal, or leaves the flash, and if the flash is
   smaller than the old table says. */
int fp_make_plan(const fp_src_t *src, uint32_t slot, uint32_t bridge_size, const xzg_layout_t *lay, uint32_t loader_size, struct fp_plan *p);

/* ---- partition table ---- */
enum fp_table_kind { FP_TABLE_UNKNOWN = 0, FP_TABLE_OLD, FP_TABLE_TARGET };
/* FP_TABLE_LEN bytes from 0x8000: type, subtype, offset, size of every entry (labels too, except for layout A) and the
   0xEBEB entry behind them; the MD5 itself is checked by the ESP side. lay: layout of a TARGET table, else NULL; src: the OLD one, else NULL. */
enum fp_table_kind fp_table_classify(const uint8_t *tbl, size_t len, const xzg_layout_t **lay, const fp_src_t **src, int *entries);

/* ---- what to do after a start ---- */
struct fp_observed {
    enum fp_table_kind table;
    uint32_t running_slot, app1; /* app1: of the old table, 0 = none */
    uint32_t j_state, j_slot;    /* last journal record */
    uint8_t marker;              /* NVS: point of no return was passed */
    uint8_t legacy;              /* old settings and a complete old firmware are there: nothing was lost yet, or somebody
                                    flashed the old firmware back and marker + journal are leftovers */
    uint8_t ready;               /* loader, certs and loader command verified, areas blank */
};
enum fp_next {
    FP_DO_REFUSE,                /* unknown table or slot: write nothing */
    FP_DO_FRESH,                 /* legacy intact: full run with countdown */
    FP_DO_SELFCOPY,              /* copy to app0 (skipped if equal), switch otadata, restart */
    FP_DO_STAGE,                 /* network, then loader + certs; no countdown, no way back */
    FP_DO_FINISH,                /* everything is there: finisher */
};
enum fp_next fp_next(const struct fp_observed *o);

/* ---- journal: 32-byte append-only records, two sectors used in turn, the valid record with the highest seq wins ---- */
#define FP_JREC_SIZE  32u
#define FP_JREC_MAGIC 0x4B475A58u   /* "XZGK"; records of the first bridge generation ("XZGJ") do not count */
struct fp_jrec { uint32_t state, seq, slot, bridge_size, flash_mb; };
void fp_jrec_encode(const struct fp_jrec *r, uint8_t out[FP_JREC_SIZE]);
/* returns the index of the next free slot (FP_SECTOR/FP_JREC_SIZE = full) and the last valid record (state NONE if none).
   Torn records (bad CRC) are skipped and never reused. */
int fp_journal_scan(const uint8_t *sector, struct fp_jrec *last);

/* ---- otadata (esp_ota_select_entry_t: u32 seq, u8 label[20], u32 state, u32 crc = crc32_le(UINT32_MAX, &seq, 4)) ---- */
#define FP_OTA_ENTRY_SIZE 32u
#define FP_OTA_IMG_VALID  0x2u
uint32_t fp_crc32_le(uint32_t crc, const uint8_t *buf, size_t len);   /* same algorithm as esp_rom_crc32_le */
int fp_ota_entry_valid(const uint8_t e[FP_OTA_ENTRY_SIZE], uint32_t *seq);
/* Entry that selects old slot 0/1 with `state`, to be written to sector *idx (the inactive one, like IDF: the other keeps
   the previous selection). Returns 1 = write it, 0 = the slot is selected already, FP_E_SLOT. */
int fp_ota_build(const uint8_t c0[FP_OTA_ENTRY_SIZE], const uint8_t c1[FP_OTA_ENTRY_SIZE], int slot, uint32_t state,
                 uint8_t out[FP_OTA_ENTRY_SIZE], int *idx);
