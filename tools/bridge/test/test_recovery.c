#include <stdio.h>
#include "recovery.h"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
int main(void)
{
    uint8_t nb = 0xAA;
    /* legacy table or app1 or unknown: normal flow, counter untouched */
    CHECK(br_rec_decide(FP_TABLE_LEGACY_A, FP_LEG_APP0, FP_ST_NONE, 0, &nb) == BR_REC_NONE && nb == 0xAA);
    CHECK(br_rec_decide(FP_TABLE_UNKNOWN, FP_LEG_APP0, FP_ST_DONE, 5, &nb) == BR_REC_NONE);
    CHECK(br_rec_decide(FP_TABLE_TARGET, FP_DEST, FP_ST_DONE, 0, &nb) == BR_REC_NONE);
    CHECK(br_rec_decide(FP_TABLE_TARGET, FP_LEG_APP1, FP_ST_DONE, 0, &nb) == BR_REC_NONE);
    /* finisher interrupted (SAFE_SET..BOOTLOADER): resume owns it */
    for (uint32_t s = FP_ST_SAFE_SET; s < FP_ST_DONE; s++) CHECK(br_rec_decide(FP_TABLE_TARGET, FP_LEG_APP0, s, 0, &nb) == BR_REC_NONE);
    /* bounce transitions 0 -> 1 -> 2 -> stay (journal DONE, or wiped by the main fw's coredump) */
    uint32_t js[] = {FP_ST_DONE, FP_ST_NONE, FP_ST_STAGED};
    for (int k = 0; k < 3; k++) {
        uint8_t b = 0;
        CHECK(br_rec_decide(FP_TABLE_TARGET, FP_LEG_APP0, js[k], b, &b) == BR_REC_RETRY_MAIN && b == 1);
        CHECK(br_rec_decide(FP_TABLE_TARGET, FP_LEG_APP0, js[k], b, &b) == BR_REC_RETRY_MAIN && b == 2);
        CHECK(br_rec_decide(FP_TABLE_TARGET, FP_LEG_APP0, js[k], b, &b) == BR_REC_STAY && b == 2);
        CHECK(br_rec_decide(FP_TABLE_TARGET, FP_LEG_APP0, js[k], 255, &b) == BR_REC_STAY && b == 2);
    }
    CHECK(br_rec_decide(FP_TABLE_TARGET, FP_LEG_APP0, FP_ST_DONE, 0, NULL) == BR_REC_RETRY_MAIN);
    /* requests: counter reset, app1 NEW (never VALID) */
    struct br_rec_out o;
    br_rec_after(BR_REQ_REINSTALL, &o); CHECK(o.bounce == 0 && o.slot == 1 && o.ota_state == FP_OTA_IMG_NEW);
    br_rec_after(BR_REQ_RETRY, &o);     CHECK(o.bounce == 0 && o.slot == 1 && o.ota_state == FP_OTA_IMG_NEW);
    /* reinstall plan: only app1, direct */
    struct fp_plan p;
    CHECK(br_rec_plan(0, &p) == FP_E_SIZE);
    CHECK(br_rec_plan(FP_DEST_MAX + 1, &p) == FP_E_SIZE);
    CHECK(br_rec_plan(FP_DEST_MAX, &p) == FP_OK && fp_stage_addr(&p, FP_DEST_MAX - 1) == FP_DEST + FP_DEST_MAX - 1);
    CHECK(br_rec_plan(1449000, &p) == FP_OK && p.n_direct == 1 && p.n_staged == 0 && p.image_size == 1449000);
    CHECK(fp_stage_addr(&p, 0) == FP_DEST && fp_stage_addr(&p, 1448999) == FP_DEST + 1448999 && fp_stage_addr(&p, 1449000) == 0);
    CHECK(FP_DEST + FP_DEST_MAX <= FP_SCRATCH);   /* never reaches littlefs/scratch */
    printf("recovery: %s (%d failures)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
