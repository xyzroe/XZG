// auto_glue.c - automations task, queue, hooks, port vtable, safe mode, rules file (A3). STEP-0 STUB: engine always off.
#include <stdlib.h>
#include <string.h>
#include "auto_glue.h"

static const char s_empty[] = "{\"v\":1,\"rules\":[]}";

void auto_glue_start(void) {}
void autos_post(const au_event_t *e) { (void)e; }
void autos_post_sys(uint8_t kind, const char *val) { (void)kind; (void)val; }
void auto_glue_mqtt_rx(const char *topic, int tlen, const char *data, int dlen) { (void)topic; (void)tlen; (void)data; (void)dlen; }
int auto_glue_mqtt_topics(const char **out, int max) { (void)out; (void)max; return 0; }

int auto_rules_read(char **buf, size_t *n)
{
    *buf = strdup(s_empty);
    *n = *buf ? strlen(*buf) : 0;
    return *buf ? 0 : -1;
}
int auto_rules_write(const char *json, size_t n) { (void)json; (void)n; return -AU_E_PERSIST; }
void auto_glue_limits(au_limits_t *l) { const au_limits_t d = AU_LIMITS_SMALL; *l = d; }
uint32_t auto_glue_blocks(void) { return 0; }

int auto_glue_check(const char *json, size_t n, au_err_t *err)
{
    au_limits_t l;
    auto_glue_limits(&l);
    au_set_t *s = autos_compile(json, n, &l, auto_glue_blocks(), err);
    if (!s) return err->code;
    autos_free(s);
    return 0;
}
int auto_glue_apply(const char *json, size_t n, bool save, au_err_t *err) { (void)save; return auto_glue_check(json, n, err) ?: AU_E_PERSIST; }
int auto_glue_run(uint8_t id) { (void)id; return -2; }
int auto_glue_enable(uint8_t id, bool on) { (void)id; (void)on; return -2; }
int auto_glue_cfg(bool on, float lat, float lon) { (void)on; (void)lat; (void)lon; return -1; }
int auto_glue_safe_off(void) { return -1; }
void auto_glue_state(auto_state_t *st) { memset(st, 0, sizeof *st); }
char *auto_glue_status_json(void) { return strdup("{\"on\":false,\"safe\":false,\"suspect\":0,\"drops\":0,\"blocks\":[],\"rules\":[]}"); }
char *auto_glue_log_text(void) { return strdup(""); }
