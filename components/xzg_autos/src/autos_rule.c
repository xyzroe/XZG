// autos_rule.c - parse/validate/compile rules JSON (A1). STEP-0 STUB: rejects everything except an empty set.
#include <stdlib.h>
#include <string.h>
#include "autos_priv.h"

struct au_set { int n; };

static const char *const s_err[] = {"ok", "json", "version", "limit", "field", "type", "dup_id",
                                    "unknown_block", "unsupported", "persist", "nomem"};

const char *autos_err_name(int code)
{
    return (code >= 0 && code < (int)(sizeof s_err / sizeof s_err[0])) ? s_err[code] : "?";
}

au_set_t *autos_compile(const char *json, size_t n, const au_limits_t *l, uint32_t blocks_mask, au_err_t *err)
{
    (void)json; (void)n; (void)l; (void)blocks_mask;
    if (err) {
        memset(err, 0, sizeof *err);
        err->code = AU_E_UNSUPPORTED;
        strcpy(err->msg, "engine not built (stub)");
    }
    return NULL;
}

void autos_free(au_set_t *s) { free(s); }
int autos_rule_count(const au_set_t *s) { return s ? s->n : 0; }
uint32_t autos_subs(const au_set_t *s) { (void)s; return 0; }
int autos_devs(const au_set_t *s, uint64_t *out, int max) { (void)s; (void)out; (void)max; return 0; }
int autos_mqtt_filters(const au_set_t *s, au_mqtt_filter_t *out, int max) { (void)s; (void)out; (void)max; return 0; }

uint16_t autos_hash(const char *key)
{
    uint32_t h = 2166136261u;
    for (; key && *key; key++)
        h = (h ^ (uint8_t)*key) * 16777619u;
    return (uint16_t)(h ^ (h >> 16));
}

bool autos_topic_match(const char *filter, const char *topic) { return filter && topic && !strcmp(filter, topic); }

bool autos_json_field(const char *json, size_t n, const char *key, char *out, size_t outn)
{
    (void)json; (void)n; (void)key;
    if (out && outn) *out = 0;
    return false;
}
