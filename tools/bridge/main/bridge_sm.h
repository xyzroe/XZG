// Bridge state machine (pure, host-testable). Order: BOOT, IMPORT, NET, CHECK (manifest + size probe, no flash writes),
// COUNTDOWN (last point to cancel), SELFCOPY (app1 bridge only: copy itself to app0, restart there), STAGE (download+write: POINT OF NO RETURN), FINISH (IRAM finisher). bridge_main.c performs the actions; this decides the transitions.
#pragma once

enum br_st { BR_BOOT, BR_IMPORT, BR_NET, BR_CHECK, BR_COUNTDOWN, BR_SELFCOPY, BR_STAGE, BR_FINISH, BR_DRY_DONE, BR_CANCELLED, BR_FAILED, BR_ST_N };
enum br_ev { BR_EV_OK, BR_EV_FAIL, BR_EV_CANCEL };
enum br_act { BR_ACT_NONE, BR_ACT_BOOT_LEGACY, BR_ACT_IDLE };

#define BR_FETCH_TRIES 3

struct br_sm {
    enum br_st st;
    int dry;          /* CONFIG_BRIDGE_DRY_RUN: STAGE ok -> DRY_DONE instead of FINISH */
    int legacy_ok;    /* legacy firmware still intact (cleared when real staging overwrote it) */
    int fetch_fails;
    int self_copy;    /* bridge runs from legacy app1: COUNTDOWN ok -> SELFCOPY (then restart from app0) */
    int resumed;      /* restarted after the point of no return (journal SELFCOPIED/STAGING..): CHECK ok -> STAGE, no countdown */
};

void br_sm_init(struct br_sm *s, int dry);
enum br_st br_sm_step(struct br_sm *s, enum br_ev ev);
int br_sm_terminal(enum br_st st);
/* what to do in a terminal state: legacy intact -> boot legacy, else idle (status page, retry by reset) */
enum br_act br_sm_action(const struct br_sm *s);
const char *br_sm_name(enum br_st st);
