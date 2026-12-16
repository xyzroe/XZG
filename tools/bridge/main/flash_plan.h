// Pure migration plan logic (host-testable, no ESP headers). Legacy layout A -> XZG_esp-idf target layout.
// See tools/bridge/README.md "Flash plan" for the step list and the power-loss table.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define FP_SECTOR        0x1000u
#define FP_FLASH_SIZE    0x400000u
#define FP_BOOT_ADDR     0x1000u   /* bootloader 0x1000..0x8000 */
#define FP_BOOT_MAX      0x7000u
#define FP_TABLE_ADDR    0x8000u
#define FP_TABLE_LEN     0xC00u
#define FP_OTADATA_ADDR  0xE000u   /* same in both layouts: 2 sectors */
#define FP_LEG_APP0      0x10000u
#define FP_LEG_APP1      0x150000u
#define FP_LEG_SLOT_SIZE 0x140000u
#define FP_DEST          0x1A0000u /* target app1 (ota_1) */
#define FP_DEST_MAX      0x190000u
#define FP_SCRATCH       0x330000u /* target littlefs area: free until the main fw formats it; never overlaps DEST */
#define FP_SCRATCH_LEN   0xB0000u
#define FP_JOURNAL       0x3F0000u /* legacy coredump sector 0x3F0000 (inside target coredump 0x3E0000..0x400000) */
#define FP_BRIDGE_MAX    0x100000u /* limit of the bridge image; whole extent treated as live code. Since WP3e a bridge in app1
                                      first copies itself to app0 (0x10000..0x110000), so staging always runs from app0 and the
                                      real limits are app0 + extent <= FP_DEST (S <= 0x190000) and S <= FP_LEG_SLOT_SIZE (0x140000);
                                      0x100000 is kept as a conservative product limit, no longer the scratch arithmetic */

enum fp_err { FP_OK = 0, FP_E_SLOT = -1, FP_E_SIZE = -2, FP_E_BRIDGE = -3, FP_E_SCRATCH = -4, FP_E_TABLE = -5, FP_E_STATE = -6 };

/* journal states, strictly increasing; each is written AFTER its step completed and was verified */
enum fp_state {
    FP_ST_NONE = 0,      /* nothing done */
    FP_ST_PRECHECKED,    /* table A verified, otadata -> bridge */
    FP_ST_SELFCOPYING,   /* app1 bridge only: copy of itself to app0 started (legacy app0 is being destroyed) */
    FP_ST_SELFCOPIED,    /* app1 bridge only: app0 == bridge (SHA-256 read-back); next: otadata -> app0, restart */
    FP_ST_STAGING,       /* image stream started (dest/scratch partially written) */
    FP_ST_STAGED,        /* SHA-256 ok, read-back CRC32 of dest+scratch stored in the journal */
    FP_ST_SAFE_SET,      /* otadata -> safe target for the finisher (legacy app0 when the bridge is overwritten) */
    FP_ST_COPIED,        /* scratch -> dest overlap copied and CRC-verified (no-op when nothing overlaps) */
    FP_ST_TABLE,         /* target table at 0x8000 written + verified */
    FP_ST_BOOTLOADER,    /* new bootloader written + verified */
    FP_ST_DONE,          /* otadata -> target app1 (final image), state NEW */
    FP_ST_COUNT
};

/* what the ROM/bootloader boots if power is lost DURING the step */
enum fp_boot { FP_BOOT_LEGACY, FP_BOOT_BRIDGE, FP_BOOT_FINAL_OR_PREV, FP_BOOT_NONE /* brick window, USB needed */ };

struct fp_range { uint32_t img_off, len, flash_addr; };   /* image bytes [img_off, img_off+len) are written to flash_addr */

struct fp_step {
    enum fp_state done;      /* journal state written when this step is complete */
    enum fp_boot during;     /* boot target if power is lost during the step */
    enum fp_boot after;      /* boot target after the step */
    uint8_t in_finisher;     /* 1 = runs inside the IRAM finisher (caches off) */
};

struct fp_plan {
    uint32_t orig_slot;                     /* slot the bridge was started from (journal running_slot) */
    uint32_t running_slot, bridge_extent, image_size;   /* running_slot: slot the bridge stages from (app0 after self-copy) */
    uint8_t self_copy;                      /* 1 = orig_slot app1: copy the bridge to app0 before staging */
    uint32_t fallback_slot;                 /* legacy slot that still holds the legacy fw (0 = destroyed by staging) */
    uint32_t overlap_lo, overlap_hi;        /* dest flash range that overlaps the running bridge (lo==hi: none) */
    int n_direct; struct fp_range direct[2];/* streamed straight to dest */
    int n_staged; struct fp_range staged[1];/* streamed to scratch, copied to dest by the finisher */
    int n_steps; struct fp_step steps[FP_ST_COUNT];
};

/* running_slot: 0x10000 or 0x150000 (bridge's own partition at start); bridge_size: image size (<= FP_BRIDGE_MAX).
   app1: plan = self-copy to app0, then the same staging as for app0 (nothing staged, dest never overlaps the bridge). */
int fp_make_plan(uint32_t running_slot, uint32_t bridge_size, uint32_t image_size, struct fp_plan *p);
/* map an image offset to its staging flash address (dest or scratch); 0 on out-of-range */
uint32_t fp_stage_addr(const struct fp_plan *p, uint32_t img_off);

/* ---- partition table check ---- */
enum fp_table_kind { FP_TABLE_UNKNOWN = 0, FP_TABLE_LEGACY_A, FP_TABLE_TARGET };
/* tbl: FP_TABLE_LEN bytes read from 0x8000. Checks type/subtype/offset/size of every entry (labels ignored) and
   that the 0xEBEB MD5 entry follows; MD5 itself is checked by the ESP side (esp_rom_md5). */
enum fp_table_kind fp_table_classify(const uint8_t *tbl, size_t len);

/* ---- resume ---- */
struct fp_observed {
    enum fp_table_kind table;   /* what is at 0x8000 now */
    uint8_t bootloader_is_new;  /* bytes at 0x1000 == embedded bootloader */
    uint8_t staged_crc_ok;      /* dest+scratch CRC32 == journal crc */
    uint32_t running_slot;
    uint8_t selfcopy_ok;        /* app0 holds the bridge image (SHA-256 of both extents equal); only used for self_copy */
};
/* returns the journal state to resume FROM (the next step is the first plan step whose done > ret), or FP_E_*.
   Self-copy plan: ret == FP_ST_SELFCOPIED while running from app1 means "only switch otadata to app0 and restart". */
int fp_resume(enum fp_state journal, const struct fp_plan *p, const struct fp_observed *o);

/* ---- journal: 32-byte append-only records in the FP_JOURNAL sector, last valid record wins ---- */
#define FP_JREC_SIZE  32u
#define FP_JREC_MAGIC 0x4A475A58u   /* "XZGJ" */
struct fp_jrec { uint32_t state, seq, running_slot, image_size, staged_crc, reserved[2]; };
void fp_jrec_encode(const struct fp_jrec *r, uint8_t out[FP_JREC_SIZE]);
/* scans a sector image; returns index of the next free slot (FP_SECTOR/FP_JREC_SIZE = full) and the last valid record
   (last->state = FP_ST_NONE if none). Torn records (bad CRC) are skipped and never reused. */
int fp_journal_scan(const uint8_t *sector, struct fp_jrec *last);

/* ---- otadata (esp_ota_select_entry_t: u32 seq, u8 label[20], u32 state, u32 crc = crc32_le(UINT32_MAX, &seq, 4)) ---- */
#define FP_OTA_ENTRY_SIZE 32u
#define FP_OTA_IMG_NEW    0x0u
#define FP_OTA_IMG_VALID  0x2u
#define FP_OTA_IMG_UNDEF  0xFFFFFFFFu
uint32_t fp_crc32_le(uint32_t crc, const uint8_t *buf, size_t len);   /* same algorithm as esp_rom_crc32_le */
/* returns 1 if the entry is valid (seq != 0xFFFFFFFF and CRC matches) */
int fp_ota_entry_valid(const uint8_t e[FP_OTA_ENTRY_SIZE], uint32_t *seq);
/* given the two current entries, build both new sectors' first 32 bytes: the higher one selects ota slot `slot`
   (seq % 2 == slot+1 % 2, i.e. (seq-1) % 2 == slot), state `state`; the other keeps the previous valid selection so
   the IDF rollback bootloader has a fallback. new_hi_idx returns which sector (0/1) holds the new entry. */
int fp_ota_build(const uint8_t cur0[FP_OTA_ENTRY_SIZE], const uint8_t cur1[FP_OTA_ENTRY_SIZE], int slot, uint32_t state,
                 uint8_t out0[FP_OTA_ENTRY_SIZE], uint8_t out1[FP_OTA_ENTRY_SIZE], int *new_idx);
