/* Device entities (MIT). See entities.h. */
#include "entities.h"
#include <string.h>
#include "api_msgs.h"

typedef struct { const char *id, *name, *unit, *icon; uint8_t kind; /* 0 sw, 1 sensor, 2 binary */
    int8_t decimals; uint8_t state_class, category; const char *dclass; } edef_t;

static const edef_t DEF[ENT_COUNT] = {
    [ENT_SCANNING]   = {"ble_scanning", "BLE scanning", "", "mdi:bluetooth", 0, 0, 0, 0, "switch"},
    [ENT_ADV_RATE]   = {"adverts_per_second", "Adverts per second", "/s", "mdi:radar", 1, 1, 1, 2, ""},
    [ENT_ADV_DROPPED] = {"adverts_dropped", "Adverts dropped", "", "mdi:tray-remove", 1, 0, 2, 2, ""},
    [ENT_CONNS]      = {"active_connections", "Active connections", "", "mdi:bluetooth-connect", 1, 0, 1, 2, ""},
    [ENT_UPTIME]     = {"uptime", "Uptime", "s", "mdi:timer-outline", 1, 0, 2, 2, "duration"},
    [ENT_HEAP]       = {"free_heap", "Free heap", "kB", "mdi:memory", 1, 1, 1, 2, "data_size"},
    [ENT_CLIENTS]    = {"clients", "Clients", "", "mdi:lan-connect", 1, 0, 1, 2, ""},
    [ENT_RUNNING]    = {"scanner_running", "Scanner running", "", "mdi:radar", 2, 0, 0, 2, "running"},
};

uint32_t entities_key(const char *s) {
    uint32_t h = 2166136261u;
    for (; *s; s++) { h *= 16777619u; h ^= (uint8_t)*s; }
    return h;
}

void entities_init(entities_t *e, const entities_cfg_t *cfg) {
    memset(e, 0, sizeof *e);
    e->cfg = *cfg;
    if (!e->cfg.period_ms) e->cfg.period_ms = 5000;
    e->start_ms = cfg->now_ms ? cfg->now_ms(cfg->ctx) : 0;
}

static float value(entities_t *e, int i) {
    const entities_cfg_t *c = &e->cfg;
    void *x = c->ctx;
    switch (i) {
    case ENT_SCANNING: return c->get_scanning && c->get_scanning(x);
    case ENT_ADV_RATE: return c->adverts_per_s ? c->adverts_per_s(x) : 0;
    case ENT_ADV_DROPPED: return c->adverts_dropped ? (float)c->adverts_dropped(x) : 0;
    case ENT_CONNS: return c->active_connections ? (float)c->active_connections(x) : 0;
    case ENT_UPTIME: return (float)((c->now_ms(x) - e->start_ms) / 1000u);
    case ENT_HEAP: return c->free_heap_bytes ? (float)(c->free_heap_bytes(x) / 1024u) : 0;
    case ENT_CLIENTS: return c->clients ? (float)c->clients(x) : 0;
    case ENT_RUNNING: return c->scanner_running && c->scanner_running(x);
    }
    return 0;
}

int entities_get_entity(void *ctx, size_t idx, uint8_t *buf, size_t cap, uint16_t *id) {
    (void)ctx;
    if (idx >= ENT_COUNT) return -1;
    const edef_t *d = &DEF[idx];
    if (d->kind == 0) {
        api_list_switch_t m; memset(&m, 0, sizeof m);
        strcpy(m.object_id, d->id); strcpy(m.name, d->name); strcpy(m.icon, d->icon); strcpy(m.device_class, d->dclass);
        m.key = entities_key(d->id); m.entity_category = d->category;
        *id = API_LIST_ENTITIES_SWITCH;
        return api_enc_list_switch(&m, buf, cap);
    }
    if (d->kind == 1) {
        api_list_sensor_t m; memset(&m, 0, sizeof m);
        strcpy(m.object_id, d->id); strcpy(m.name, d->name); strcpy(m.icon, d->icon);
        strcpy(m.unit_of_measurement, d->unit); strcpy(m.device_class, d->dclass);
        m.key = entities_key(d->id); m.accuracy_decimals = d->decimals; m.state_class = d->state_class;
        m.entity_category = d->category;
        *id = API_LIST_ENTITIES_SENSOR;
        return api_enc_list_sensor(&m, buf, cap);
    }
    api_list_binary_sensor_t m; memset(&m, 0, sizeof m);
    strcpy(m.object_id, d->id); strcpy(m.name, d->name); strcpy(m.icon, d->icon); strcpy(m.device_class, d->dclass);
    m.key = entities_key(d->id); m.entity_category = d->category;
    *id = API_LIST_ENTITIES_BINARY_SENSOR;
    return api_enc_list_binary_sensor(&m, buf, cap);
}

static int enc_state(entities_t *e, size_t idx, float v, uint8_t *buf, size_t cap, uint16_t *id) {
    uint32_t key = entities_key(DEF[idx].id);
    if (DEF[idx].kind == 0) { api_switch_state_t m = {key, v != 0}; *id = API_SWITCH_STATE; return api_enc_switch_state(&m, buf, cap); }
    if (DEF[idx].kind == 1) { api_sensor_state_t m = {key, v, false}; *id = API_SENSOR_STATE; return api_enc_sensor_state(&m, buf, cap); }
    api_binary_sensor_state_t m = {key, v != 0, false};
    *id = API_BINARY_SENSOR_STATE;
    (void)e;
    return api_enc_binary_sensor_state(&m, buf, cap);
}

int entities_get_state(void *ctx, size_t idx, uint8_t *buf, size_t cap, uint16_t *id) {
    entities_t *e = ctx;
    if (idx >= ENT_COUNT) return -1;
    return enc_state(e, idx, value(e, (int)idx), buf, cap, id);
}

int entities_handle_msg(void *ctx, uint16_t id, const uint8_t *body, size_t len) {
    entities_t *e = ctx;
    if (id != API_SWITCH_COMMAND_REQUEST) return 0;
    api_switch_cmd_t m = {0};
    if (api_dec_switch_cmd(&m, body, len) && m.key == entities_key(DEF[ENT_SCANNING].id) && e->cfg.set_scanning)
        e->cfg.set_scanning(e->cfg.ctx, m.state);
    return 1;
}

void entities_tick(entities_t *e, uint32_t now) {
    if (!e->cfg.push) return;
    bool all = !e->have_last || (uint32_t)(now - e->last_push_ms) >= e->cfg.period_ms;
    for (int i = 0; i < ENT_COUNT; i++) {
        float v = value(e, i);
        if (!all && v == e->last[i]) continue;
        if (i == ENT_UPTIME && !all) continue; /* periodic only */
        uint8_t b[160]; uint16_t id;
        int n = enc_state(e, (size_t)i, v, b, sizeof b, &id);
        if (n > 0) e->cfg.push(e->cfg.ctx, id, b, (size_t)n);
        e->last[i] = v;
    }
    if (all) { e->last_push_ms = now; e->have_last = true; }
}
