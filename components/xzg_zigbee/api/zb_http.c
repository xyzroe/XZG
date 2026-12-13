#include "sdkconfig.h"
#if CONFIG_XZG_ZIGBEE
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "zb_http.h"
#include "zb_types.h"
#include "xzg_zigbee.h"
#include "esp_log.h"
#include "../core/zb_trace.h"

// REST /api/zigbee/* over the core API (docs/ZIGBEE_INTERFACES.md §4). One wildcard URI per method; the path
// after "/api/zigbee/" selects the endpoint. Errors: HTTP 4xx/5xx + {"error":"text"}.

#define TAG "zb_http"
#define ZB_PREFIX "/api/zigbee/"
#define ZB_MAX_BODY 2048 // settings and set/rename payloads are small; bigger bodies are rejected before buffering
#define ZB_NAME_MAX 48   // zb_device_t.name[48]

static const zb_http_hooks_t *s_hooks;

void zb_http_set_hooks(const zb_http_hooks_t *hooks) { s_hooks = hooks; }

// ---- weak fallbacks: until the core task (line A) provides the real ones ----
__attribute__((weak)) esp_err_t zb_core_permit_join(uint8_t seconds, uint64_t ieee)
{
    (void)seconds;
    (void)ieee;
    return ESP_ERR_NOT_SUPPORTED;
}
__attribute__((weak)) esp_err_t zb_core_rename(uint64_t ieee, const char *name)
{
    (void)ieee;
    (void)name;
    return ESP_ERR_NOT_SUPPORTED;
}
__attribute__((weak)) esp_err_t zb_core_remove(uint64_t ieee, bool force)
{
    (void)ieee;
    (void)force;
    return ESP_ERR_NOT_SUPPORTED;
}
__attribute__((weak)) esp_err_t zb_core_reinterview(uint64_t ieee)
{
    (void)ieee;
    return ESP_ERR_NOT_SUPPORTED;
}
__attribute__((weak)) esp_err_t zb_core_set_values(uint64_t ieee, uint8_t ep, const cJSON *values)
{
    (void)ieee;
    (void)ep;
    (void)values;
    return ESP_ERR_NOT_SUPPORTED;
}
__attribute__((weak)) cJSON *xzg_zigbee_devices_json(void) { return NULL; }
__attribute__((weak)) esp_err_t xzg_zigbee_device_json(uint64_t ieee, cJSON **out)
{
    (void)ieee;
    (void)out;
    return ESP_ERR_NOT_SUPPORTED;
}

// ---- helpers ----
static const char *status_text(int code)
{
    switch (code)
    {
    case 200: return "200 OK";
    case 400: return "400 Bad Request";
    case 404: return "404 Not Found";
    case 409: return "409 Conflict";
    case 413: return "413 Payload Too Large";
    case 501: return "501 Not Implemented";
    case 503: return "503 Service Unavailable";
    case 504: return "504 Gateway Timeout";
    default: return "500 Internal Server Error";
    }
}

static esp_err_t reply(httpd_req_t *req, int code, cJSON *json) // consumes json
{
    char *str = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!str)
        return httpd_resp_send_500(req);
    httpd_resp_set_status(req, status_text(code));
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(req, str);
    free(str);
    return err;
}

static cJSON *simple(const char *key, const char *value)
{
    cJSON *j = cJSON_CreateObject();
    if (j) cJSON_AddStringToObject(j, key, value);
    return j;
}

static esp_err_t fail(httpd_req_t *req, int code, const char *msg)
{
    ESP_LOGW(TAG, "%s -> %d %s", req->uri, code, msg);
    return reply(req, code, simple("error", msg));
}

static esp_err_t ok_reply(httpd_req_t *req)
{
    cJSON *j = cJSON_CreateObject();
    if (j) cJSON_AddBoolToObject(j, "ok", true);
    return reply(req, 200, j);
}

static int http_code(esp_err_t e, const char **msg)
{
    *msg = "failed";
    switch (e)
    {
    case ESP_ERR_NOT_SUPPORTED: *msg = "notSupported"; return 501;
    case ESP_ERR_NOT_FOUND: *msg = "notFound"; return 404;
    case ESP_ERR_INVALID_ARG: *msg = "badRequest"; return 400;
    case ESP_ERR_INVALID_STATE: *msg = "busy"; return 409;
    case ESP_ERR_TIMEOUT: *msg = "timeout"; return 504;
    case ESP_ERR_NOT_ALLOWED: *msg = "uartBusy"; return 409; // the UART is in another port mode (USB bridge)
    default: return 500;
    }
}

static esp_err_t core_fail(httpd_req_t *req, esp_err_t e)
{
    const char *msg;
    return fail(req, http_code(e, &msg), msg);
}

// "00124b0012345678"; also accepts "0x", ":" and upper case
static bool parse_ieee(const char *s, uint64_t *out)
{
    if (!s) return false;
    if (strncmp(s, "0x", 2) == 0) s += 2;
    uint64_t v = 0;
    int n = 0;
    for (; *s; s++)
    {
        if (*s == ':') continue;
        unsigned char c = (unsigned char)tolower((unsigned char)*s);
        int d = isdigit(c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0 || ++n > 16) return false;
        v = (v << 4) | (uint64_t)d;
    }
    if (n != 16) return false;
    *out = v;
    return true;
}

static bool cfg_ready(void) { return s_hooks && s_hooks->cfg_get; }

// Full settings object with the "is the local coordinator on" flag; NULL when config access is missing
static cJSON *cfg_json(bool *on)
{
    *on = false;
    if (!cfg_ready()) return NULL;
    cJSON *cfg = s_hooks->cfg_get();
    const cJSON *m = cJSON_GetObjectItem(cfg, "zbMode");
    *on = cJSON_IsNumber(m) ? m->valueint == 1 : false;
    return cfg;
}

// every endpoint but settings answers 409 while the coordinator is off
static esp_err_t guard(httpd_req_t *req, bool on, const cJSON *cfg)
{
    if (!cfg) return fail(req, 503, "notReady");
    return on ? ESP_OK : fail(req, 409, "disabled");
}

static cJSON *read_body(httpd_req_t *req, esp_err_t *err)
{
    *err = ESP_OK;
    if (req->content_len <= 0) { *err = ESP_ERR_INVALID_ARG; return NULL; }
    if (req->content_len > ZB_MAX_BODY) { *err = ESP_ERR_INVALID_SIZE; return NULL; }
    char *buf = malloc((size_t)req->content_len + 1);
    if (!buf) { *err = ESP_ERR_NO_MEM; return NULL; }
    size_t got = 0;
    for (int tries = 0; got < req->content_len;)
    {
        int r = httpd_req_recv(req, buf + got, req->content_len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT && ++tries < 10) continue;
        if (r <= 0)
        {
            free(buf);
            *err = ESP_FAIL;
            return NULL;
        }
        got += (size_t)r;
    }
    buf[got] = 0;
    cJSON *j = cJSON_Parse(buf);
    free(buf);
    if (!j) *err = ESP_ERR_INVALID_ARG;
    return j;
}

static esp_err_t body_fail(httpd_req_t *req, esp_err_t e)
{
    if (e == ESP_ERR_INVALID_SIZE) return fail(req, 413, "tooLarge");
    if (e == ESP_ERR_NO_MEM) return fail(req, 500, "noMem");
    return fail(req, 400, "badRequest");
}

static void set_if_missing(cJSON *j, const char *key, cJSON *v) // v is consumed
{
    if (!cJSON_HasObjectItem(j, key)) cJSON_AddItemToObject(j, key, v);
    else cJSON_Delete(v);
}

// core status + defaults for every key of §4, so the UI gets one stable shape even while the core is a stub
static cJSON *status_json(const cJSON *cfg)
{
    cJSON *j = xzg_zigbee_status_json();
    if (!j) j = cJSON_CreateObject();
    if (!cJSON_IsObject(j)) return j;
    const cJSON *m = cJSON_GetObjectItem(cfg, "zbMode");
    const cJSON *md = cJSON_GetObjectItem(cfg, "zbMaxDev");
    const cJSON *u = cJSON_GetObjectItem(cfg, "zbLibUrl");
    const char *url = cJSON_IsString(u) ? u->valuestring : "";
    set_if_missing(j, "mode", cJSON_CreateNumber(m ? m->valueint : 0));
    set_if_missing(j, "state", cJSON_CreateString("down"));
    set_if_missing(j, "adapter", cJSON_CreateString("zstack"));
    set_if_missing(j, "fw", cJSON_CreateString(""));
    set_if_missing(j, "ieee", cJSON_CreateString(""));
    set_if_missing(j, "channel", cJSON_CreateNumber(0));
    set_if_missing(j, "panId", cJSON_CreateString(""));
    set_if_missing(j, "extPanId", cJSON_CreateString(""));
    set_if_missing(j, "permitJoin", cJSON_CreateNumber(0));
    set_if_missing(j, "devices", cJSON_CreateNumber(0));
    set_if_missing(j, "maxDevices", cJSON_CreateNumber(md ? md->valueint : 150));
    set_if_missing(j, "rxDrop", cJSON_CreateNumber(0));
    set_if_missing(j, "uptime", cJSON_CreateNumber(0));
    cJSON *lib = cJSON_GetObjectItem(j, "lib");
    if (!lib) lib = cJSON_AddObjectToObject(j, "lib");
    if (cJSON_IsObject(lib))
    {
        set_if_missing(lib, "url", cJSON_CreateString(url));
        set_if_missing(lib, "state", cJSON_CreateString(url[0] ? "ok" : "off"));
        set_if_missing(lib, "cached", cJSON_CreateNumber(0));
    }
    return j;
}

// ---- endpoints (cfg belongs to the router) ----
static esp_err_t get_status(httpd_req_t *req, bool on, const cJSON *cfg)
{
    esp_err_t e = guard(req, on, cfg);
    if (e != ESP_OK) return e;
    return reply(req, 200, status_json(cfg));
}

static esp_err_t get_devices(httpd_req_t *req, bool on, const cJSON *cfg)
{
    esp_err_t e = guard(req, on, cfg);
    if (e != ESP_OK) return e;
    cJSON *j = xzg_zigbee_devices_json();
    return j ? reply(req, 200, j) : fail(req, 501, "notSupported");
}

static esp_err_t get_device(httpd_req_t *req, bool on, const cJSON *cfg)
{
    char q[64], val[40];
    uint64_t ieee;
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK || httpd_query_key_value(q, "ieee", val, sizeof(val)) != ESP_OK ||
        !parse_ieee(val, &ieee))
        return fail(req, 400, "badRequest");
    esp_err_t e = guard(req, on, cfg);
    if (e != ESP_OK) return e;
    cJSON *j = NULL;
    e = xzg_zigbee_device_json(ieee, &j);
    if (e != ESP_OK) return core_fail(req, e);
    return reply(req, 200, j);
}

__attribute__((weak)) esp_err_t zb_api_glue_cmd(const cJSON *j);
// Zigbee groups (src/zb_glue.c -> core/groups.c)
__attribute__((weak)) cJSON *xzg_zigbee_groups_json(void);                          // {"groups":[GROUP...]}
__attribute__((weak)) cJSON *xzg_zigbee_group_json(uint16_t id);                   // GROUP, NULL = unknown
__attribute__((weak)) esp_err_t zb_api_group_cmd(const cJSON *j, cJSON **out);     // command, *out = result object
__attribute__((weak)) cJSON *zb_glue_lib_lookup(const char *manuf, const char *model);

static void url_decode(char *s)
{
    char *o = s;
    for (; *s; s++, o++)
    {
        unsigned v;
        if (*s == '+') *o = ' ';
        else if (*s == '%' && s[1] && s[2] && sscanf(s + 1, "%2x", &v) == 1) { *o = (char)v; s += 2; }
        else *o = *s;
    }
    *o = 0;
}

// GET /api/zigbee/lib?manuf=<manufacturerName>&model=<modelId>: library lookup without a device (debug, also
// without radio): first call starts the chain, repeat until "state" != "pending".
static esp_err_t get_lib(httpd_req_t *req)
{
    char q[200], m[100] = "", n[100] = "";
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK) return fail(req, 400, "badRequest");
    httpd_query_key_value(q, "manuf", m, sizeof(m));
    httpd_query_key_value(q, "model", n, sizeof(n));
    url_decode(m);
    url_decode(n);
    cJSON *j = zb_glue_lib_lookup ? zb_glue_lib_lookup(m, n) : NULL;
    return j ? reply(req, 200, j) : fail(req, 501, "notSupported");
}
__attribute__((weak)) cJSON *zb_diag_device_json(uint64_t ieee);
__attribute__((weak)) cJSON *zb_diag_map_json(void);

static esp_err_t get_diag(httpd_req_t *req, bool on, const cJSON *cfg)
{
    char q[64], val[40];
    uint64_t ieee;
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK || httpd_query_key_value(q, "ieee", val, sizeof(val)) != ESP_OK ||
        !parse_ieee(val, &ieee))
        return fail(req, 400, "badRequest");
    esp_err_t e = guard(req, on, cfg);
    if (e != ESP_OK) return e;
    cJSON *j = zb_diag_device_json ? zb_diag_device_json(ieee) : NULL;
    return j ? reply(req, 200, j) : fail(req, 501, "notSupported");
}

static esp_err_t map_req(httpd_req_t *req, bool on, const cJSON *cfg, bool refresh) // GET = cached map, POST = start a scan
{
    esp_err_t e = guard(req, on, cfg);
    if (e != ESP_OK) return e;
    if (refresh)
    {
        cJSON *c = simple("op", "map");
        e = zb_api_glue_cmd ? zb_api_glue_cmd(c) : ESP_ERR_NOT_SUPPORTED;
        cJSON_Delete(c);
        if (e != ESP_OK) return core_fail(req, e);
        return ok_reply(req);
    }
    cJSON *j = zb_diag_map_json ? zb_diag_map_json() : NULL;
    return j ? reply(req, 200, j) : fail(req, 501, "notSupported");
}

// GET /api/zigbee/groups[?id=N]: all groups or one; POST /api/zigbee/groups {action,...}: create / rename / member / set / restore;
// DELETE /api/zigbee/groups?id=N: delete (docs/ZIGBEE_INTERFACES.md §9)
static esp_err_t groups_req(httpd_req_t *req, bool on, const cJSON *cfg, httpd_method_t method)
{
    esp_err_t e = guard(req, on, cfg);
    if (e != ESP_OK) return e;
    char q[64], val[16];
    bool one = httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK && httpd_query_key_value(q, "id", val, sizeof(val)) == ESP_OK;
    long id = one ? strtol(val, NULL, 10) : 0;
    if (one && (id < ZB_GROUP_ID_MIN || id > ZB_GROUP_ID_MAX)) return fail(req, 400, "badRequest");
    if (method == HTTP_GET)
    {
        if (!xzg_zigbee_groups_json) return fail(req, 501, "notSupported");
        cJSON *j = one ? xzg_zigbee_group_json((uint16_t)id) : xzg_zigbee_groups_json();
        if (!j) return fail(req, one ? 404 : 500, one ? "notFound" : "failed");
        return reply(req, 200, j);
    }
    cJSON *b = read_body(req, &e);
    if (method == HTTP_DELETE)
    {
        if (b) cJSON_Delete(b);
        b = one ? cJSON_CreateObject() : NULL;
        if (b) cJSON_AddNumberToObject(b, "id", id);
    }
    if (!b) return method == HTTP_POST ? body_fail(req, e) : fail(req, 400, "badRequest");
    if (method == HTTP_DELETE) cJSON_AddStringToObject(b, "action", "delete");
    cJSON *out = NULL;
    e = zb_api_group_cmd ? zb_api_group_cmd(b, &out) : ESP_ERR_NOT_SUPPORTED;
    cJSON_Delete(b);
    if (e != ESP_OK) { cJSON_Delete(out); return core_fail(req, e); }
    return out ? reply(req, 200, out) : ok_reply(req);
}

static esp_err_t get_settings(httpd_req_t *req)
{
    if (!cfg_ready()) return fail(req, 503, "notReady");
    cJSON *j = s_hooks->cfg_get();
    if (!j) return httpd_resp_send_500(req);
    cJSON_AddBoolToObject(j, "restart", false);
    return reply(req, 200, j);
}

static esp_err_t post_permit_join(httpd_req_t *req, bool on, const cJSON *cfg)
{
    esp_err_t e = guard(req, on, cfg);
    if (e != ESP_OK) return e;
    esp_err_t err;
    cJSON *b = read_body(req, &err);
    if (!b) return body_fail(req, err);
    if (!cJSON_IsObject(b)) { cJSON_Delete(b); return fail(req, 400, "badRequest"); }
    const cJSON *t = cJSON_GetObjectItem(b, "time");
    const cJSON *iv = cJSON_GetObjectItem(b, "ieee");
    uint64_t ieee = 0;
    int time = cJSON_IsNumber(t) ? t->valueint : 0;
    bool via = cJSON_IsString(iv) && iv->valuestring[0]; // permit only via that router
    bool bad = via && !parse_ieee(iv->valuestring, &ieee);
    cJSON_Delete(b);
    if (bad || time < 0 || time > 254) return fail(req, 400, "badRequest"); // 254 s = longest permit-join window
    e = zb_core_permit_join((uint8_t)time, ieee);
    if (e != ESP_OK) return core_fail(req, e);
    cJSON *j = cJSON_CreateObject();
    if (j)
    {
        cJSON_AddBoolToObject(j, "ok", true);
        cJSON_AddNumberToObject(j, "permitJoin", time);
    }
    return reply(req, 200, j);
}

// rename / remove / reinterview / set: {"ieee":"..", ...}
static esp_err_t device_cmd(httpd_req_t *req, const char *what, bool on, const cJSON *cfg)
{
    esp_err_t e = guard(req, on, cfg);
    if (e != ESP_OK) return e;
    esp_err_t err;
    cJSON *b = read_body(req, &err);
    if (!b) return body_fail(req, err);
    uint64_t ieee;
    const cJSON *iv = cJSON_GetObjectItem(b, "ieee");
    if (!cJSON_IsObject(b) || !parse_ieee(cJSON_IsString(iv) ? iv->valuestring : NULL, &ieee))
    {
        cJSON_Delete(b);
        return fail(req, 400, "badRequest");
    }
    if (strcmp(what, "rename") == 0)
    {
        const cJSON *n = cJSON_GetObjectItem(b, "name");
        if (!cJSON_IsString(n) || !n->valuestring[0] || strlen(n->valuestring) >= ZB_NAME_MAX) e = ESP_ERR_INVALID_ARG;
        else e = zb_core_rename(ieee, n->valuestring);
    }
    else if (strcmp(what, "remove") == 0)
        e = zb_core_remove(ieee, cJSON_IsTrue(cJSON_GetObjectItem(b, "force")));
    else if (strcmp(what, "reinterview") == 0)
        e = zb_core_reinterview(ieee);
    else if (strcmp(what, "diag") == 0) // {"ieee","op":"binds"|"reporting"|"bind"|"unbind"|"report",...} -> async
    {
        const char *op = cJSON_GetStringValue(cJSON_GetObjectItem(b, "op"));
        e = op && zb_api_glue_cmd ? zb_api_glue_cmd(b) : ESP_ERR_INVALID_ARG;
    }
    else if (strcmp(what, "options") == 0) // {"ieee","options":{"key":value|null}} -> merged into the device options
    {
        cJSON_DeleteItemFromObject(b, "op");
        cJSON_AddStringToObject(b, "op", "options");
        e = cJSON_IsObject(cJSON_GetObjectItem(b, "options")) && zb_api_glue_cmd ? zb_api_glue_cmd(b) : ESP_ERR_INVALID_ARG;
    }
    else if (strcmp(what, "set") == 0)
    {
        const cJSON *ep = cJSON_GetObjectItem(b, "ep");
        const cJSON *val = cJSON_GetObjectItem(b, "values");
        if (!cJSON_IsNumber(ep) || ep->valueint < 1 || ep->valueint > 240 || !cJSON_IsObject(val)) e = ESP_ERR_INVALID_ARG;
        else e = zb_core_set_values(ieee, (uint8_t)ep->valueint, val);
    }
    else e = ESP_ERR_NOT_FOUND;
    cJSON_Delete(b);
    if (e != ESP_OK) return core_fail(req, e);
    return ok_reply(req);
}

// ---- trace level (GET/POST /api/zigbee/log {"level":0..2,"persist":true}) ----
static esp_err_t log_json(httpd_req_t *req)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return httpd_resp_send_500(req);
    cJSON_AddNumberToObject(j, "level", zb_trace_level());
    cJSON_AddNumberToObject(j, "dropped", zb_trace_dropped());
    return reply(req, 200, j);
}

static esp_err_t post_log(httpd_req_t *req)
{
    esp_err_t err;
    cJSON *b = read_body(req, &err);
    if (!b) return body_fail(req, err);
    cJSON *l = cJSON_GetObjectItem(b, "level");
    cJSON *p = cJSON_GetObjectItem(b, "persist");
    bool ok = cJSON_IsNumber(l) && l->valueint >= 0 && l->valueint <= ZB_TR_FRAMES;
    if (ok) ok = zb_trace_set((uint8_t)l->valueint, !cJSON_IsFalse(p));
    cJSON_Delete(b);
    if (!ok) return fail(req, 400, "badLevel");
    return log_json(req);
}

// ---- routing ----
static esp_err_t route(httpd_req_t *req)
{
    char path[40];
    strlcpy(path, req->uri, sizeof(path));
    char *q = strchr(path, '?');
    if (q) *q = 0;
    if (strncmp(path, ZB_PREFIX, strlen(ZB_PREFIX)) != 0) return fail(req, 404, "notFound");
    const char *ep = path + strlen(ZB_PREFIX);
    bool on = false;
    cJSON *cfg = strcmp(ep, "settings") && strcmp(ep, "log") ? cfg_json(&on) : NULL; // settings work while the coordinator is off
    esp_err_t e;
    if (req->method == HTTP_GET)
    {
        if (!strcmp(ep, "settings")) e = get_settings(req);
        else if (!strcmp(ep, "log")) e = log_json(req);
        else if (!strcmp(ep, "status")) e = get_status(req, on, cfg);
        else if (!strcmp(ep, "devices")) e = get_devices(req, on, cfg);
        else if (!strcmp(ep, "device")) e = get_device(req, on, cfg);
        else if (!strcmp(ep, "diag")) e = get_diag(req, on, cfg);
        else if (!strcmp(ep, "lib")) e = get_lib(req);
        else if (!strcmp(ep, "map")) e = map_req(req, on, cfg, false);
        else if (!strcmp(ep, "groups")) e = groups_req(req, on, cfg, HTTP_GET);
        else e = fail(req, 404, "notFound");
    }
    else
    {
        if (!strcmp(ep, "log")) e = post_log(req);
        else if (!strcmp(ep, "permit_join")) e = post_permit_join(req, on, cfg);
        else if (!strcmp(ep, "map")) e = map_req(req, on, cfg, true);
        else if (!strncmp(ep, "device/", 7)) e = device_cmd(req, ep + 7, on, cfg);
        else if (!strcmp(ep, "groups")) e = groups_req(req, on, cfg, HTTP_POST);
        else e = fail(req, 404, "notFound");
    }
    if (cfg) cJSON_Delete(cfg);
    return e;
}

static esp_err_t zb_get(httpd_req_t *req) { return route(req); }
static esp_err_t zb_post(httpd_req_t *req) { return route(req); }
static esp_err_t zb_delete(httpd_req_t *req)
{
    char path[40];
    strlcpy(path, req->uri, sizeof(path));
    if (!strncmp(path, ZB_PREFIX "groups", strlen(ZB_PREFIX "groups"))) return groups_req(req, false, NULL, HTTP_DELETE);
    return fail(req, 404, "notFound");
}

static const httpd_uri_t s_uris[] = {
    {.uri = ZB_PREFIX "*", .method = HTTP_GET, .handler = zb_get},
    {.uri = ZB_PREFIX "*", .method = HTTP_POST, .handler = zb_post},
    {.uri = ZB_PREFIX "groups", .method = HTTP_DELETE, .handler = zb_delete}, // remove a group (?id=N)
};

esp_err_t zb_http_register(httpd_handle_t server)
{
    for (size_t i = 0; i < sizeof(s_uris) / sizeof(s_uris[0]); i++)
    {
        esp_err_t e = s_hooks && s_hooks->register_uri ? s_hooks->register_uri(server, &s_uris[i])
                                                       : httpd_register_uri_handler(server, &s_uris[i]);
        if (e != ESP_OK && e != ESP_ERR_HTTPD_HANDLER_EXISTS)
        {
            ESP_LOGE(TAG, "register %s failed: %s", s_uris[i].uri, esp_err_to_name(e));
            return e;
        }
    }
    return ESP_OK;
}
#endif // CONFIG_XZG_ZIGBEE
