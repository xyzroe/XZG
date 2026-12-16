// Post-rollback recovery (pure, host-testable). After a finished migration the new bootloader (rollback enabled) falls back
// to app0 (= the bridge) when the new firmware in app1 resets before it marked itself valid. The bridge then retries the
// main firmware up to BR_REC_MAX_BOUNCE times (NVS bridge/bounce) and afterwards stays in RECOVERY mode (reinstall/retry).
#pragma once
#include <stdint.h>
#include "flash_plan.h"

#define BR_REC_MAX_BOUNCE 2

enum br_rec_act {
    BR_REC_NONE,        /* not post-rollback (legacy table, journal mid-finisher, or not app0): normal migration flow */
    BR_REC_RETRY_MAIN,  /* bounce++ (stored), otadata -> app1 NEW, restart */
    BR_REC_STAY,        /* stay in the bridge: recovery mode (network + page, reinstall / try again) */
};

/* table: what is at 0x8000; running: running slot address; journal: last journal state (FP_ST_NONE if none/unreadable);
   bounce: NVS bridge/bounce (0 if missing). *new_bounce: value to store for RETRY_MAIN (unchanged otherwise). */
enum br_rec_act br_rec_decide(enum fp_table_kind table, uint32_t running, uint32_t journal, uint8_t bounce, uint8_t *new_bounce);

/* user requests in recovery mode */
enum br_rec_req { BR_REQ_NONE, BR_REQ_REINSTALL, BR_REQ_RETRY };
/* what the bridge stores/selects for a request after it succeeded (reinstall: after the verified write).
   Both reset the counter to 0 and select app1 with state NEW (so the bootloader still does its rollback accounting). */
struct br_rec_out { uint8_t bounce; int slot; uint32_t ota_state; };
void br_rec_after(enum br_rec_req req, struct br_rec_out *o);

/* reinstall plan: the whole app image straight to target app1 (FP_DEST), nothing staged, no table/bootloader work.
   FP_E_SIZE when image_size is 0 or > FP_DEST_MAX. */
int br_rec_plan(uint32_t image_size, struct fp_plan *p);
