// autos_eval.c - matching, conditions, action runner, wait/mode state machine (A1). STEP-0 STUB.
#include "autos_priv.h"

static const autos_port_t *s_port;
static au_set_t *s_set;

void autos_engine_init(const autos_port_t *p) { s_port = p; }
void autos_engine_swap(au_set_t *s) { autos_free(s_set); s_set = s; }
void autos_engine_event(const au_event_t *e) { (void)e; (void)s_port; }
uint32_t autos_engine_tick(uint32_t now_ms) { (void)now_ms; return 1000; }
bool autos_engine_run(uint8_t id) { (void)id; return false; }
bool autos_engine_enable(uint8_t id, bool on) { (void)id; (void)on; return false; }
uint32_t autos_engine_drops(void) { return 0; }

size_t autos_engine_status_json(char *out, size_t n)
{
    if (n < 3) { if (n) *out = 0; return 0; }
    out[0] = '['; out[1] = ']'; out[2] = 0;
    return 2;
}
