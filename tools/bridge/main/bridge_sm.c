#include "bridge_sm.h"

void br_sm_init(struct br_sm *s, int dry)
{
    s->st = BR_BOOT; s->dry = dry; s->legacy_ok = 1; s->fetch_fails = 0; s->self_copy = 0; s->resumed = 0;
}

int br_sm_terminal(enum br_st st) { return st == BR_DRY_DONE || st == BR_CANCELLED || st == BR_FAILED; }

enum br_st br_sm_step(struct br_sm *s, enum br_ev ev)
{
    enum br_st st = s->st, n = st;
    if (br_sm_terminal(st)) return st;
    if (ev == BR_EV_CANCEL) {   /* allowed only before the point of no return (BOOT..COUNTDOWN); SELFCOPY/STAGE/FINISH: ignored */
        if (st <= BR_COUNTDOWN) n = BR_CANCELLED;
        return s->st = n;
    }
    int ok = ev == BR_EV_OK;
    switch (st) {
    case BR_BOOT:      n = ok ? BR_IMPORT : BR_FAILED; break;   /* precheck failed: nothing was written */
    case BR_IMPORT:    n = ok ? BR_NET : BR_FAILED; break;      /* settings matter: no migration without them */
    case BR_NET:       n = ok ? BR_CHECK : BR_NET; break;       /* keep waiting (AP fallback runs meanwhile) */
    case BR_CHECK:     /* manifest + plan + size probe: nothing is written, so retry freely */
        if (ok) { n = s->resumed ? BR_STAGE : BR_COUNTDOWN; s->fetch_fails = 0; }
        else n = s->legacy_ok && ++s->fetch_fails >= BR_FETCH_TRIES ? BR_FAILED : BR_CHECK;   /* nothing to go back to: keep trying */
        break;
    case BR_COUNTDOWN: n = ok ? (s->self_copy && !s->dry ? BR_SELFCOPY : BR_STAGE) : BR_FAILED; break;
    case BR_SELFCOPY:  /* legacy app0 is (partly) overwritten: failure -> idle in the bridge, reset redoes the copy */
        s->legacy_ok = 0;
        n = ok ? BR_STAGE : BR_FAILED;
        break;
    case BR_STAGE:     /* legacy_ok only in a dry run */
        if (ok) { n = s->dry ? BR_DRY_DONE : BR_FINISH; s->fetch_fails = 0; }
        else n = s->legacy_ok && ++s->fetch_fails >= BR_FETCH_TRIES ? BR_FAILED : BR_STAGE;
        break;
    case BR_FINISH:    n = BR_FAILED; break;   /* fw_finish returns only on (rolled back) failure */
    default: break;
    }
    return s->st = n;
}

enum br_act br_sm_action(const struct br_sm *s)
{
    if (!br_sm_terminal(s->st)) return BR_ACT_NONE;
    return s->legacy_ok ? BR_ACT_BOOT_LEGACY : BR_ACT_IDLE;
}

const char *br_sm_name(enum br_st st)
{
    static const char *n[BR_ST_N] = {"boot", "import", "network", "check", "countdown", "copying bridge to app0 (do not power off)", "installing the loader (point of no return)", "last step", "dry-run done", "cancelled", "failed"};
    return st < BR_ST_N ? n[st] : "?";
}
