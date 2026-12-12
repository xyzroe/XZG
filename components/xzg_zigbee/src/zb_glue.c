// Integration glue (stage 1 PoC): core <-> library <-> handlers <-> MQTT.
// Everything here runs in the zb_core task except the MQTT set/cmd entry points (they post to the core queue).
#include <stdio.h>
#include <string.h>
#include "xzg_zigbee.h"
#include "zb_core.h"
#include "zb_handlers.h"
#include "zb_lib.h"
#include "zb_mqtt.h"
#include "../core/zb_port.h"

static const char *TAG = "zb_glue";

// ---------------------------------------------------------------- library
static void lib_done(uint32_t hash, esp_err_t res, const zb_desc_t *d, void *ctx)
{
    (void)d;
    (void)ctx;
    uint16_t r = res == ESP_OK ? 1 : res == ESP_ERR_NOT_FOUND ? 2 : (res == ESP_ERR_INVALID_STATE || res == ESP_ERR_NOT_SUPPORTED || res == ESP_ERR_INVALID_RESPONSE) ? 3 : 0;
    uint8_t b[4] = {hash, hash >> 8, hash >> 16, hash >> 24};
    zb_cmd_post(ZB_CMD_LIB_DONE, 0, r, b, 4);
}

// names of list (prop or act) for one endpoint, NULL-terminated; NULL when no description (generic)
static const char *const *names_for(const zb_device_t *d, uint8_t ep, bool act, const char **buf, int cap)
{
    const zb_desc_t *ds = (const zb_desc_t *)d->desc;
    if (!ds)
        return NULL;
    const zb_lib_ref_t *l = act ? ds->act : ds->prop;
    uint16_t n = act ? ds->n_act : ds->n_prop;
    int k = 0;
    for (uint16_t i = 0; i < n && k < cap - 1; i++)
        if (!ep || l[i].ep == ep || !l[i].ep)
            buf[k++] = l[i].name;
    buf[k] = NULL;
    return buf;
}

static const cJSON *desc_opt(const zb_device_t *d) { return d->desc ? ((const zb_desc_t *)d->desc)->options : NULL; }

static int tx(const zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len)
{
    return zb_core_send_zcl(d, ep, cluster, zcl, len) == ESP_OK ? 0 : -1;
}

// ---------------------------------------------------------------- hooks from the core
void zb_hook_aps_rx(zb_device_t *d, const zb_evt_t *e)
{
    if (e->profile != 0x0104 && e->profile != 0xC05E)
        return;
    const char *buf[ZB_LIB_MAX_REF + 1];
    const char *const *props = names_for(d, e->src_ep, false, buf, ZB_LIB_MAX_REF + 1);
    int n = zb_handlers_rx(d, e->src_ep, e->cluster, e->data, e->len, props);
    if (n > 0)
        zb_mqtt_publish_device(d, false);
}

void zb_hook_device_event(const zb_device_t *cd, const char *event)
{
    zb_device_t *d = (zb_device_t *)cd;
    if (!strcmp(event, "left")) {
        zb_mqtt_publish_event(event, d->ieee);
        zb_mqtt_remove(d->ieee);
        return;
    }
    if (!strcmp(event, "joined") || !strcmp(event, "interviewFinished") || !strcmp(event, "interviewFailed") || !strcmp(event, "limitReached"))
        zb_mqtt_publish_event(event, d->ieee);
    if (!strcmp(event, "interviewFinished") || !strcmp(event, "joined")) {
        zb_mqtt_publish_avail(d->ieee, true);
        zb_mqtt_publish_device(d, true);
    }
    if (!strcmp(event, "library")) {
        if (d->lib_state == ZB_LIB_MISSING)
            zb_mqtt_publish_event("libraryMissing", d->ieee);
        ZB_LOGI(TAG, "%s: library %s", d->name, d->lib_state == ZB_LIB_OK ? "ok" : d->lib_state == ZB_LIB_MISSING ? "missing" : "generic");
    }
}

void zb_hook_status(void) { zb_mqtt_publish_status(); }

void zb_glue_set(zb_device_t *d, uint8_t ep, const char *json)
{
    cJSON *v = cJSON_Parse(json);
    if (!v)
        return;
    const char *buf[ZB_LIB_MAX_REF + 1];
    const char *const *acts = names_for(d, ep, true, buf, ZB_LIB_MAX_REF + 1);
    int n = zb_handlers_set(d, ep, v, acts);
    ZB_LOGI(TAG, "%s set %s: %d command(s)", d->name, json, n);
    cJSON_Delete(v);
}

void zb_glue_tick(void) { zb_mqtt_tick(); }

// ---------------------------------------------------------------- MQTT core side (MQTT task -> queue)
static int m_set(uint64_t ieee, uint8_t ep, const char *values_json)
{
    return zb_cmd_post(ZB_CMD_SET, ieee, ep, values_json, strlen(values_json)) == ESP_OK ? 0 : -1;
}

static int m_cmd(const char *name, const char *json)
{
    cJSON *j = cJSON_Parse(json ? json : "{}");
    uint64_t ieee = 0;
    const cJSON *ie = cJSON_GetObjectItem(j, "ieee");
    if (cJSON_IsString(ie))
        zb_ieee_parse(ie->valuestring, &ieee);
    int r = -1;
    if (!strcmp(name, "permitJoin")) {
        const cJSON *t = cJSON_GetObjectItem(j, "time");
        r = zb_permit_join(cJSON_IsNumber(t) ? (t->valueint > 254 ? 254 : t->valueint < 0 ? 0 : t->valueint) : 180);
    } else if (ieee && !strcmp(name, "remove"))
        r = zb_cmd_post(ZB_CMD_REMOVE, ieee, 0, NULL, 0);
    else if (ieee && !strcmp(name, "reinterview"))
        r = zb_cmd_post(ZB_CMD_REINTERVIEW, ieee, 0, NULL, 0);
    else if (ieee && !strcmp(name, "rename")) {
        const cJSON *n = cJSON_GetObjectItem(j, "name");
        if (cJSON_IsString(n))
            r = zb_cmd_post(ZB_CMD_RENAME, ieee, 0, n->valuestring, strlen(n->valuestring));
    }
    cJSON_Delete(j);
    return r == ESP_OK ? 0 : -1;
}

static const zb_mqtt_core_t s_mcore = {.find = zb_dev_find, .set = m_set, .cmd = m_cmd, .status = xzg_zigbee_status_json};

void zb_glue_init(const char *lib_url)
{
    zb_handlers_set_tx(tx);
    zb_handlers_set_desc_opt(desc_opt);
    zb_mqtt_set_core(&s_mcore);
    char root[64];
    snprintf(root, sizeof(root), "%s/lib", zb_fs_root());
    zb_lib_cfg_t lc = {.url = lib_url, .root = root, .on_done = lib_done};
    if (zb_lib_init(&lc) != ESP_OK)
        ZB_LOGE(TAG, "library client start failed");
    // devices restored from the DB: load their descriptions (from the cache, no network when cached)
    for (int i = 0; i < zb_dev_count(); i++) {
        zb_device_t *d = zb_dev_at(i);
        if (d->lib_hash && d->interview == ZB_IV_DONE && zb_lib_request(d->lib_hash, d->manuf, d->model) == ESP_OK)
            d->lib_state = ZB_LIB_PENDING;
    }
}

// ---------------------------------------------------------------- REST (api/zb_http.c weak symbols)
esp_err_t zb_core_permit_join(uint8_t seconds, uint64_t ieee)
{
    (void)ieee; // TODO stage 2: permit via one router
    return zb_permit_join(seconds);
}
esp_err_t zb_core_rename(uint64_t ieee, const char *name) { return zb_cmd_post(ZB_CMD_RENAME, ieee, 0, name, strlen(name)); }
esp_err_t zb_core_remove(uint64_t ieee, bool force)
{
    (void)force; // TODO stage 2: force = drop without leave (core reads evt.tsn)
    return zb_cmd_post(ZB_CMD_REMOVE, ieee, 0, NULL, 0);
}
esp_err_t zb_core_reinterview(uint64_t ieee) { return zb_cmd_post(ZB_CMD_REINTERVIEW, ieee, 0, NULL, 0); }
esp_err_t zb_core_set_values(uint64_t ieee, uint8_t ep, const cJSON *values)
{
    char *s = cJSON_PrintUnformatted(values);
    if (!s)
        return ESP_ERR_NO_MEM;
    esp_err_t e = zb_cmd_post(ZB_CMD_SET, ieee, ep, s, strlen(s));
    cJSON_free(s);
    return e;
}
cJSON *xzg_zigbee_devices_json(void)
{
    return zb_api_devices_json(); // locks inside
}
esp_err_t xzg_zigbee_device_json(uint64_t ieee, cJSON **out)
{
    *out = zb_api_device_json(ieee); // locks inside
    if (*out) {
        zb_core_lock();
        zb_device_t *d = zb_dev_find(ieee);
        if (d && d->state)
            cJSON_AddItemToObject(*out, "state", cJSON_Duplicate(d->state, true));
        zb_core_unlock();
    }
    return *out ? ESP_OK : ESP_ERR_NOT_FOUND;
}
