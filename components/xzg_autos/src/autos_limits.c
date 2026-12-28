// autos_limits.c - per-rule rate limit (10 runs / 10 s -> off 60 s) and global action cap (20/s) (A1).
// Chaining depth is AU_CHAIN_MAX (autos_eval.c); the loop-guard echo cache lives in the glue.
#include "autos_priv.h"

uint32_t au_drops;
static uint32_t s_cap_t0, s_cap_n;

bool au_rate_block(au_rule_t *r, uint32_t now)
{
    if (r->off_until) {
        if ((int32_t)(now - r->off_until) < 0) return true;
        r->off_until = 0;
    }
    if (now - r->rate_t0 >= 10000) { r->rate_t0 = now; r->rate_n = 0; }
    if (++r->rate_n <= 10) return false;
    r->off_until = (now + 60000) | 1;
    r->rate_n = 0;
    strcpy(r->res, "rate");
    if (au_port->log) au_port->log(r->id, "rate limit, off 60 s");
    if (au_port->state) au_port->state(r->id, r->res);
    return true;
}

bool au_cap_take(uint32_t now)
{
    if (now - s_cap_t0 >= 1000) { s_cap_t0 = now; s_cap_n = 0; }
    if (++s_cap_n <= 20) return true;
    au_drops++;
    return false;
}
