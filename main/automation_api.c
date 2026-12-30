// automation_api.c - /api/automation* REST handlers (A4). Contract: PLAN §9, xzg_automation_component/SCHEMA.md §C5, automation_glue.h.
// All routes go through access_register() (login + IP lists). Every POST needs "X-XZG: 1"; an Origin header, when
// present, must name the same host as the Host header (CSRF guard for the cookie session).
#include "automation_api.h"
#include "automation_glue.h"
#include "access.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "cJSON.h"
#include "esp_log.h"

static const char *TAG = "automation_api";

/* ---------------------------------------------------------------- answers */

static esp_err_t send_json(httpd_req_t *req, const char *status, const char *body)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, body);
}

static esp_err_t send_ok(httpd_req_t *req) { return send_json(req, "200 OK", "{\"ok\":true}"); }

// {"err":code[,"path":..][,"msg":..]}
static esp_err_t send_err(httpd_req_t *req, const char *status, const char *code, const char *path, const char *msg)
{
    cJSON *o = cJSON_CreateObject();
    char *s = NULL;
    if (o)
    {
        cJSON_AddStringToObject(o, "err", code);
        if (path) { cJSON_AddStringToObject(o, "path", path); }
        if (msg && *msg) { cJSON_AddStringToObject(o, "msg", msg); }
        s = cJSON_PrintUnformatted(o);
        cJSON_Delete(o);
    }
    esp_err_t r = send_json(req, status, s ? s : "{\"err\":\"nomem\"}");
    free(s);
    return r;
}

static esp_err_t send_au_err(httpd_req_t *req, int code, const au_err_t *e)
{
    if (code == AU_E_PERSIST) { return send_err(req, "500 Internal Server Error", "persist", NULL, NULL); }
    if (code == AU_E_NOMEM) { return send_err(req, "500 Internal Server Error", "nomem", NULL, NULL); }
    return send_err(req, "400 Bad Request", au_err_name(code), e ? e->path : "", e ? e->msg : NULL);
}

/* ---------------------------------------------------------------- guards */

// "X-XZG: 1" and Origin host == Host
static bool post_allowed(httpd_req_t *req)
{
    char h[8] = "";
    if (httpd_req_get_hdr_value_str(req, "X-XZG", h, sizeof(h)) != ESP_OK || strcmp(h, "1") != 0) { return false; }
    size_t ol = httpd_req_get_hdr_value_len(req, "Origin");
    if (ol == 0) { return true; }
    char origin[96], host[80];
    if (ol >= sizeof(origin) || httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) != ESP_OK) { return false; }
    if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK) { return false; }
    const char *o = strstr(origin, "://");
    o = o ? o + 3 : origin;
    size_t n = strcspn(o, "/"); // origin has no path, but be lenient
    return n == strlen(host) && strncasecmp(o, host, n) == 0;
}

#define GUARD(req)                                                                                \
    do                                                                                            \
    {                                                                                             \
        if (!post_allowed(req)) { return send_err(req, "403 Forbidden", "forbidden", NULL, NULL); } \
    } while (0)

// Reads the whole body (max bytes); *out malloc'd, NUL-terminated. 0 ok, 1 too big, -1 io/oom.
static int read_body(httpd_req_t *req, size_t max, char **out, size_t *len)
{
    *out = NULL;
    *len = 0;
    if (req->content_len > max) { return 1; }
    char *b = malloc(req->content_len + 1);
    if (!b) { return -1; }
    size_t got = 0;
    int slow = 0;
    while (got < req->content_len)
    {
        int r = httpd_req_recv(req, b + got, req->content_len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT && ++slow < 5) { continue; } // a stalled client must not pin the server task
        if (r <= 0) { free(b); return -1; }
        got += (size_t)r;
    }
    b[got] = 0;
    *out = b;
    *len = got;
    return 0;
}

// Small JSON body (/run, /rule, /cfg, /safe): parsed object or NULL (answer already sent).
static cJSON *small_body(httpd_req_t *req)
{
    char *b;
    size_t n;
    int r = read_body(req, 256, &b, &n);
    if (r == 1) { send_err(req, "400 Bad Request", "limit", "", NULL); return NULL; }
    if (r < 0) { send_err(req, "500 Internal Server Error", "nomem", NULL, NULL); return NULL; }
    cJSON *j = cJSON_ParseWithLength(b, n);
    free(b);
    if (!cJSON_IsObject(j))
    {
        cJSON_Delete(j);
        send_err(req, "400 Bad Request", "json", "", NULL);
        return NULL;
    }
    return j;
}

/* ---------------------------------------------------------------- GET */

static esp_err_t h_status(httpd_req_t *req)
{
    char *s = au_glue_status_json();
    if (!s) { return send_err(req, "500 Internal Server Error", "nomem", NULL, NULL); }
    esp_err_t r = send_json(req, "200 OK", s);
    free(s);
    return r;
}

static esp_err_t h_rules_get(httpd_req_t *req)
{
    char *b = NULL;
    size_t n = 0;
    if (au_rules_read(&b, &n) != 0 || !b) { free(b); return send_err(req, "500 Internal Server Error", "persist", NULL, NULL); }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t r = httpd_resp_send(req, b, (ssize_t)n);
    free(b);
    return r;
}

static esp_err_t h_log(httpd_req_t *req)
{
    char *s = au_glue_log_text();
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t r = httpd_resp_sendstr(req, s ? s : "");
    free(s);
    return r;
}

/* ---------------------------------------------------------------- POST */

static esp_err_t rules_file(httpd_req_t *req, bool save)
{
    GUARD(req);
    au_limits_t l;
    au_glue_limits(&l);
    char *b;
    size_t n;
    int r = read_body(req, l.file, &b, &n);
    if (r == 1) { return send_err(req, "400 Bad Request", "limit", "", NULL); }
    if (r < 0) { return send_err(req, "500 Internal Server Error", "nomem", NULL, NULL); }
    au_err_t e = {0};
    int c = save ? au_glue_apply(b, n, true, &e) : au_glue_check(b, n, &e);
    free(b);
    if (c != 0)
    {
        ESP_LOGW(TAG, "%s: %s at %s", save ? "save" : "check", au_err_name(c), e.path);
        return send_au_err(req, c, &e);
    }
    return send_ok(req);
}

static esp_err_t h_rules_post(httpd_req_t *req) { return rules_file(req, true); }
static esp_err_t h_check(httpd_req_t *req) { return rules_file(req, false); }

static int rule_id(cJSON *j)
{
    cJSON *id = cJSON_GetObjectItem(j, "id");
    return cJSON_IsNumber(id) && id->valuedouble >= 1 && id->valuedouble <= 255 && id->valuedouble == (int)id->valuedouble
               ? (int)id->valuedouble
               : -1;
}

static esp_err_t id_result(httpd_req_t *req, int c)
{
    if (c == 0) { return send_ok(req); }
    if (c == -1) { return send_err(req, "404 Not Found", "field", "id", NULL); }
    if (c == -3) { return send_err(req, "500 Internal Server Error", "persist", NULL, NULL); }
    return send_err(req, "409 Conflict", "off", NULL, NULL);
}

static esp_err_t h_run(httpd_req_t *req)
{
    GUARD(req);
    cJSON *j = small_body(req);
    if (!j) { return ESP_OK; }
    int id = rule_id(j);
    cJSON_Delete(j);
    if (id < 0) { return send_err(req, "400 Bad Request", "field", "id", "id 1..255 required"); }
    return id_result(req, au_glue_run((uint8_t)id));
}

// GET /api/automation/check?id=N: conditions of rule N evaluated now, nothing runs.
// 200 {"id":N,"c":[{"i":0,"ok":true,"v":"21.5"},..]}; 404 no such rule; 409 engine off / safe mode / busy
static esp_err_t h_check_rule(httpd_req_t *req)
{
    char q[24], v[8];
    int id = 0;
    if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK && httpd_query_key_value(q, "id", v, sizeof v) == ESP_OK)
    {
        id = atoi(v);
    }
    if (id < 1 || id > 255) { return send_err(req, "400 Bad Request", "field", "id", "id 1..255 required"); }
    char *c = NULL;
    int r = au_glue_check_rule((uint8_t)id, &c);
    if (r == -3) { return send_err(req, "500 Internal Server Error", "nomem", NULL, NULL); }
    if (r != 0) { return id_result(req, r); }
    size_t n = strlen(c) + 24;
    char *o = malloc(n);
    if (o) { snprintf(o, n, "{\"id\":%d,\"c\":%s}", id, c[0] ? c : "[]"); }
    free(c);
    if (!o) { return send_err(req, "500 Internal Server Error", "nomem", NULL, NULL); }
    esp_err_t e = send_json(req, "200 OK", o);
    free(o);
    return e;
}

static esp_err_t h_rule(httpd_req_t *req)
{
    GUARD(req);
    cJSON *j = small_body(req);
    if (!j) { return ESP_OK; }
    int id = rule_id(j);
    cJSON *on = cJSON_GetObjectItem(j, "on");
    bool v = cJSON_IsTrue(on);
    bool okb = cJSON_IsBool(on);
    cJSON_Delete(j);
    if (id < 0) { return send_err(req, "400 Bad Request", "field", "id", "id 1..255 required"); }
    if (!okb) { return send_err(req, "400 Bad Request", "type", "on", "bool required"); }
    int c = au_glue_enable((uint8_t)id, v);
    return id_result(req, c);
}

static esp_err_t h_cfg(httpd_req_t *req)
{
    GUARD(req);
    cJSON *j = small_body(req);
    if (!j) { return ESP_OK; }
    cJSON *on = cJSON_GetObjectItem(j, "on"), *la = cJSON_GetObjectItem(j, "lat"), *lo = cJSON_GetObjectItem(j, "lon");
    // optional protection settings (SCHEMA "Settings"): absent = unchanged
    static const struct { const char *k; int lo, hi; } tk[] = {{"rateN", 1, 100}, {"rateWin", 1, 255}, {"rateOff", 1, 3600}, {"cap", 1, 100}, {"delay", 10, 600}};
    int tv[5];
    const char *bad = NULL;
    for (int i = 0; i < 5 && !bad; i++) {
        cJSON *x = cJSON_GetObjectItem(j, tk[i].k);
        tv[i] = -1;
        if (!x) { continue; }
        if (!cJSON_IsNumber(x) || x->valuedouble != (double)x->valueint || x->valueint < tk[i].lo || x->valueint > tk[i].hi) { bad = tk[i].k; }
        else { tv[i] = x->valueint; }
    }
    bad = bad ? bad : (on && !cJSON_IsBool(on)) ? "on" : (la && !cJSON_IsNumber(la)) ? "lat" : (lo && !cJSON_IsNumber(lo)) ? "lon" : NULL;
    if (!bad && la && (la->valuedouble < -90 || la->valuedouble > 90)) { bad = "lat"; }
    if (!bad && lo && (lo->valuedouble < -180 || lo->valuedouble > 180)) { bad = "lon"; }
    if (bad)
    {
        cJSON_Delete(j);
        return send_err(req, "400 Bad Request", "field", bad, NULL);
    }
    float lat, lon;
    if (!la || !lo) { au_glue_latlon(&lat, &lon); }
    if (la) { lat = (float)la->valuedouble; }
    if (lo) { lon = (float)lo->valuedouble; }
    bool v = on ? cJSON_IsTrue(on) : au_glue_on();
    cJSON_Delete(j);
    au_glue_tune_set(tv[0], tv[1], tv[2], tv[3], tv[4]);
    if (au_glue_cfg(v, lat, lon) != 0) { return send_err(req, "500 Internal Server Error", "persist", NULL, NULL); }
    return send_ok(req);
}

static esp_err_t h_safe(httpd_req_t *req)
{
    GUARD(req);
    cJSON *j = small_body(req);
    if (!j) { return ESP_OK; }
    bool off = cJSON_IsTrue(cJSON_GetObjectItem(j, "off"));
    cJSON_Delete(j);
    if (!off) { return send_err(req, "400 Bad Request", "field", "off", "\"off\":true required"); }
    if (au_glue_safe_off() != 0) { return send_err(req, "409 Conflict", "off", NULL, NULL); }
    return send_ok(req);
}

/* ---------------------------------------------------------------- registration */

esp_err_t au_api_register(httpd_handle_t server)
{
    static const struct
    {
        const char *uri;
        httpd_method_t m;
        esp_err_t (*h)(httpd_req_t *);
    } T[] = {
        {"/api/automation", HTTP_GET, h_status},           {"/api/automation/rules", HTTP_GET, h_rules_get},
        {"/api/automation/rules", HTTP_POST, h_rules_post}, {"/api/automation/check", HTTP_POST, h_check},
        {"/api/automation/run", HTTP_POST, h_run},          {"/api/automation/rule", HTTP_POST, h_rule},
        {"/api/automation/cfg", HTTP_POST, h_cfg},          {"/api/automation/safe", HTTP_POST, h_safe},
        {"/api/automation/log", HTTP_GET, h_log},          {"/api/automation/check", HTTP_GET, h_check_rule},
    };
    for (size_t i = 0; i < sizeof(T) / sizeof(T[0]); i++)
    {
        httpd_uri_t u = {.uri = T[i].uri, .method = T[i].m, .handler = T[i].h};
        esp_err_t e = access_register(server, &u);
        if (e != ESP_OK)
        {
            ESP_LOGE(TAG, "register %s: %d", T[i].uri, e);
            return e;
        }
    }
    return ESP_OK;
}
