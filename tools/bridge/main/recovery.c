#include "recovery.h"
#include <string.h>

enum br_rec_act br_rec_decide(enum fp_table_kind table, uint32_t running, uint32_t journal, uint8_t bounce, uint8_t *new_bounce)
{
    if (table != FP_TABLE_TARGET || running != FP_LEG_APP0) return BR_REC_NONE;
    if (journal >= FP_ST_SAFE_SET && journal < FP_ST_DONE) return BR_REC_NONE;   /* finisher interrupted: resume owns it */
    if (bounce < BR_REC_MAX_BOUNCE) {
        if (new_bounce) *new_bounce = (uint8_t)(bounce + 1);
        return BR_REC_RETRY_MAIN;
    }
    return BR_REC_STAY;
}

void br_rec_after(enum br_rec_req req, struct br_rec_out *o)
{
    (void)req;
    o->bounce = 0;
    o->slot = 1;
    o->ota_state = FP_OTA_IMG_NEW;
}

int br_rec_plan(uint32_t image_size, struct fp_plan *p)
{
    memset(p, 0, sizeof *p);
    if (!image_size || image_size > FP_DEST_MAX) return FP_E_SIZE;
    p->orig_slot = p->running_slot = FP_LEG_APP0;
    p->image_size = image_size;
    p->n_direct = 1;
    p->direct[0] = (struct fp_range){0, image_size, FP_DEST};
    return FP_OK;
}
