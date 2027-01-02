#include "access.h"
#include "const/keys.h"
#include "config.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "psa/crypto.h"
#include "lwip/sockets.h"
#include "net6.h"
#include "utils/websec_logic.h"
#include "esp_timer.h"
#include <stdlib.h>
#include <string.h>

#define TAG "access"
#define MAX_RULES 16
#define MAX_SESSIONS 4
#define COOKIE "xzg_sid"
#define SID_HDR "X-XZG-Session" // #443: session id in a header (page in an iframe, no cookies there)

AccessConfigStruct accessCfg;

typedef ipu_rule_t rule_t; // IPv4 rules are stored IPv4-mapped (utils/ip6util.h)

static rule_t s_allow[MAX_RULES], s_deny[MAX_RULES];
static int s_nallow, s_ndeny;
static char s_sess[MAX_SESSIONS][WS_SID_LEN + 1];
static int s_sess_next;
static ws_lim_t s_lim; // failed-login limiter, RAM only

/* ---------- config ---------- */

static void defaults(AccessConfigStruct *c)
{
    memset(c, 0, sizeof(*c));
    strcpy(c->user, "admin");
    c->svc = ACC_SVC_WEB;
}

void serializeAccessConfigToJson(const AccessConfigStruct *c, cJSON *obj)
{
    cJSON_AddBoolToObject(obj, "accAuth", c->authEn);
    cJSON_AddStringToObject(obj, "accUser", c->user);
    cJSON_AddBoolToObject(obj, "accPassSet", c->pass[0] != 0);
    cJSON_AddBoolToObject(obj, "accListEn", c->listEn);
    cJSON_AddStringToObject(obj, "accAllow", c->allow);
    cJSON_AddStringToObject(obj, "accDeny", c->deny);
    cJSON_AddBoolToObject(obj, "accSvcWeb", c->svc & ACC_SVC_WEB);
    cJSON_AddBoolToObject(obj, "accSvcBridge", c->svc & ACC_SVC_BRIDGE);
    cJSON_AddBoolToObject(obj, "accSvcBle", c->svc & ACC_SVC_BLE);
}

void access_from_json(AccessConfigStruct *c, const cJSON *o)
{
    defaults(c);
    const cJSON *i;
    c->authEn = cJSON_IsTrue(cJSON_GetObjectItem(o, "authEn"));
    if (cJSON_IsString(i = cJSON_GetObjectItem(o, "user")))
        strlcpy(c->user, i->valuestring, sizeof(c->user));
    if (cJSON_IsString(i = cJSON_GetObjectItem(o, "pass")))
        strlcpy(c->pass, i->valuestring, sizeof(c->pass));
    c->listEn = cJSON_IsTrue(cJSON_GetObjectItem(o, "listEn"));
    if (cJSON_IsString(i = cJSON_GetObjectItem(o, "allow")))
        strlcpy(c->allow, i->valuestring, sizeof(c->allow));
    if (cJSON_IsString(i = cJSON_GetObjectItem(o, "deny")))
        strlcpy(c->deny, i->valuestring, sizeof(c->deny));
    if (cJSON_IsNumber(i = cJSON_GetObjectItem(o, "svc")))
        c->svc = (uint8_t)i->valueint & ACC_SVC_ALL;
}

void access_to_json(const AccessConfigStruct *c, cJSON *o)
{
    cJSON_AddBoolToObject(o, "authEn", c->authEn);
    cJSON_AddStringToObject(o, "user", c->user);
    cJSON_AddStringToObject(o, "pass", c->pass);
    cJSON_AddBoolToObject(o, "listEn", c->listEn);
    cJSON_AddStringToObject(o, "allow", c->allow);
    cJSON_AddStringToObject(o, "deny", c->deny);
    cJSON_AddNumberToObject(o, "svc", c->svc);
}

/* ---------- IP lists ---------- */

static bool parse_rule(const char *t, rule_t *r) { return ipu_parse_rule(t, r); }

// Parses "a.b.c.d[/n]" / "2001:db8::/32" entries separated by space , ; newline. Returns count, or -1 (bad entry copied to *bad).
static int parse_list(const char *s, rule_t *out, char *bad, size_t bsz)
{
    int n = 0;
    char tok[56];
    while (*s)
    {
        while (*s == ' ' || *s == ',' || *s == ';' || *s == '\n' || *s == '\r' || *s == '\t')
            s++;
        if (!*s)
            break;
        size_t l = 0;
        while (s[l] && !strchr(" ,;\n\r\t", s[l]))
            l++;
        strlcpy(tok, s, l + 1 < sizeof(tok) ? l + 1 : sizeof(tok));
        s += l;
        if (n >= MAX_RULES || !parse_rule(tok, &out[n]))
        {
            if (bad)
                strlcpy(bad, tok, bsz);
            return -1;
        }
        n++;
    }
    return n;
}

void access_apply(void)
{
    s_nallow = parse_list(accessCfg.allow, s_allow, NULL, 0);
    s_ndeny = parse_list(accessCfg.deny, s_deny, NULL, 0);
    if (s_nallow < 0)
        s_nallow = 0;
    if (s_ndeny < 0)
        s_ndeny = 0;
    memset(s_sess, 0, sizeof(s_sess)); // settings changed: sign everybody out
}

static bool hit(const rule_t *r, int n, const ipu_addr_t *ip)
{
    for (int i = 0; i < n; i++)
        if (ipu_rule_hit(&r[i], ip))
            return true;
    return false;
}

static bool allowed_with(const AccessConfigStruct *c, const rule_t *al, int nal, const rule_t *de, int nde,
                         const ipu_addr_t *ip, unsigned svc)
{
    if (!c->listEn || !(c->svc & svc))
        return true;
    if (hit(de, nde, ip))
        return false;
    if (nal > 0 && !hit(al, nal, ip))
        return false;
    return true;
}

// Native IPv6 peers go through the same lists as IPv4 (an IPv4-only allow list therefore blocks them), and - for every
// service, lists on or off - through the IPv6 LAN guard (networkCfg.ip6LanOnly, see net6.h).
bool access_ip_allowed(const ipu_addr_t *ip, unsigned svc)
{
    if (!ip)
        return true; // no peer address (cannot happen for TCP)
    if (networkCfg.ip6LanOnly && !net6_peer_is_local(ip))
        return false;
    if (!accessCfg.listEn || !(accessCfg.svc & svc))
        return true;
    return allowed_with(&accessCfg, s_allow, s_nallow, s_deny, s_ndeny, ip, svc);
}

static bool fd_peer(int fd, ipu_addr_t *ip)
{
    struct sockaddr_storage ss;
    socklen_t l = sizeof(ss);
    return getpeername(fd, (struct sockaddr *)&ss, &l) == 0 && ipu_from_sockaddr(ip, (struct sockaddr *)&ss);
}

bool access_fd_allowed(int fd, unsigned svc)
{
    ipu_addr_t ip;
    bool ok = access_ip_allowed(fd_peer(fd, &ip) ? &ip : NULL, svc);
    if (!ok)
    {
        char b[48];
        ESP_LOGW(TAG, "blocked %s (service %u)", ipu_ntop(&ip, b, sizeof(b)), svc);
    }
    return ok;
}

bool access_req_ip(httpd_req_t *req, ipu_addr_t *ip)
{
    return fd_peer(httpd_req_to_sockfd(req), ip);
}

/* ---------- password ---------- */

static void hex(const uint8_t *in, size_t n, char *out)
{
    for (size_t i = 0; i < n; i++)
        sprintf(out + 2 * i, "%02x", in[i]);
}

static void hash_pass(const char *salt, const char *pass, char *out64)
{
    uint8_t h[32];
    size_t hl = 0;
    char buf[100];
    snprintf(buf, sizeof(buf), "%s%s", salt, pass);
    if (psa_hash_compute(PSA_ALG_SHA_256, (const uint8_t *)buf, strlen(buf), h, sizeof(h), &hl) != PSA_SUCCESS)
        memset(h, 0, sizeof(h));
    hex(h, 32, out64);
}

static void set_password(AccessConfigStruct *c, const char *pass)
{
    uint8_t s[8];
    esp_fill_random(s, sizeof(s));
    char salt[17], h[65];
    hex(s, sizeof(s), salt);
    hash_pass(salt, pass, h);
    snprintf(c->pass, sizeof(c->pass), "%s$%s", salt, h);
}

static bool check_pass(const char *user, const char *pass)
{
    if (strcmp(user, accessCfg.user) != 0)
        return false;
    const char *d = strchr(accessCfg.pass, '$');
    if (!d)
        return false;
    char salt[17] = {0}, h[65];
    strlcpy(salt, accessCfg.pass, d - accessCfg.pass + 1 < 17 ? d - accessCfg.pass + 1 : 17);
    hash_pass(salt, pass, h);
    int diff = 0;
    for (int i = 0; i < 64; i++)
        diff |= h[i] ^ d[1 + i];
    return diff == 0;
}

/* ---------- form -> config ---------- */

static const char *fstr(const cJSON *f, const char *k)
{
    const cJSON *i = cJSON_GetObjectItem(f, k);
    return cJSON_IsString(i) ? i->valuestring : NULL;
}
static bool fchk(const cJSON *f, const char *k)
{
    const char *v = fstr(f, k);
    return v && (!strcmp(v, "on") || !strcmp(v, "1") || !strcmp(v, "true"));
}

const char *access_update_from_form(const cJSON *form, const ipu_addr_t *reqIp)
{
    static char err[96];
    AccessConfigStruct n = accessCfg;
    n.authEn = fchk(form, "accAuth");
    const char *u = fstr(form, "accUser");
    if (u && u[0])
        strlcpy(n.user, u, sizeof(n.user));
    const char *p = fstr(form, "accPass");
    if (p && p[0])
    {
        if (strlen(p) < 4 || strlen(p) > 32)
            return "Password must be 4-32 characters";
        set_password(&n, p);
    }
    if (fchk(form, "accClear")) // wipe the stored login: login off, user and password gone
    {
        n.authEn = false;
        strcpy(n.user, "admin");
        n.pass[0] = 0;
    }
    if (n.authEn && !n.pass[0])
        return "Set a password before enabling the login";
    n.listEn = fchk(form, "accListEn");
    const char *a = fstr(form, "accAllow"), *d = fstr(form, "accDeny");
    if (a)
        strlcpy(n.allow, a, sizeof(n.allow));
    if (d)
        strlcpy(n.deny, d, sizeof(n.deny));
    n.svc = ws_acc_svc(n.svc, n.listEn, fchk(form, "accSvcWeb"), fchk(form, "accSvcBridge"), fchk(form, "accSvcBle"),
                       ACC_SVC_WEB, ACC_SVC_BRIDGE, ACC_SVC_BLE);

    rule_t al[MAX_RULES], de[MAX_RULES];
    char bad[56] = "";
    int nal = parse_list(n.allow, al, bad, sizeof(bad));
    if (nal < 0)
    {
        snprintf(err, sizeof(err), "Bad whitelist entry: %s", bad);
        return err;
    }
    int nde = parse_list(n.deny, de, bad, sizeof(bad));
    if (nde < 0)
    {
        snprintf(err, sizeof(err), "Bad blacklist entry: %s", bad);
        return err;
    }
    if (reqIp && !allowed_with(&n, al, nal, de, nde, reqIp, ACC_SVC_WEB))
        return "These lists would block your own address for the web interface";
    accessCfg = n;
    saveAccessConfig(&accessCfg);
    access_apply();
    return NULL;
}

// A backup may come from another network: its IP lists must not lock out the browser that restores it. The lists are
// kept, only their switch goes off. (A login without a password is ignored by authed(), a bad list by access_apply().)
const char *access_restore_check(cJSON *o, const ipu_addr_t *reqIp)
{
    AccessConfigStruct *n = malloc(sizeof(*n));
    rule_t al[MAX_RULES], de[MAX_RULES];
    bool ok = true;
    if (n)
    {
        access_from_json(n, o);
        int nal = parse_list(n->allow, al, NULL, 0), nde = parse_list(n->deny, de, NULL, 0);
        nal = nal < 0 ? 0 : nal; // as access_apply()
        nde = nde < 0 ? 0 : nde;
        if (reqIp)
            ok = allowed_with(n, al, nal, de, nde, reqIp, ACC_SVC_WEB);
    }
    const bool keep = n && ok;
    free(n);
    if (keep)
        return NULL;
    cJSON_DeleteItemFromObject(o, "listEn");
    cJSON_AddBoolToObject(o, "listEn", false);
    return "The IP lists of this backup would block your own address: restored, but switched off (General page)";
}

/* ---------- HTTP gate ---------- */

static int b64v(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

// 0 = no Basic header, 1 = right, -1 = wrong
static int basic_ok(httpd_req_t *req)
{
    char h[200];
    if (httpd_req_get_hdr_value_str(req, "Authorization", h, sizeof(h)) != ESP_OK || strncasecmp(h, "Basic ", 6))
        return 0;
    char dec[130];
    int n = 0, acc = 0, bits = 0;
    for (const char *s = h + 6; *s && *s != '='; s++)
    {
        int v = b64v(*s);
        if (v < 0)
            continue;
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            if (n < (int)sizeof(dec) - 1)
                dec[n++] = (char)((acc >> bits) & 0xFF);
        }
    }
    dec[n] = 0;
    char *c = strchr(dec, ':');
    if (!c)
        return -1;
    *c = 0;
    return check_pass(dec, c + 1) ? 1 : -1;
}

// slot of the session cookie, or -1
static int cookie_slot(httpd_req_t *req)
{
    char h[160];
    if (httpd_req_get_hdr_value_str(req, "Cookie", h, sizeof(h)) != ESP_OK)
        return -1;
    char *p = strstr(h, COOKIE "=");
    return p ? ws_sid_find(p + sizeof(COOKIE), s_sess, MAX_SESSIONS) : -1;
}
static bool cookie_ok(httpd_req_t *req) { return cookie_slot(req) >= 0; }

// slot of the X-XZG-Session header, or -1. Not an ambient credential: a foreign page cannot set it cross-origin.
static int hdr_slot(httpd_req_t *req)
{
    char h[WS_SID_LEN + 2]; // one extra char: a longer value fails ws_sid_hdr_ok instead of being cut to 32
    size_t l = httpd_req_get_hdr_value_len(req, SID_HDR);
    if (l == 0 || l >= sizeof(h) || httpd_req_get_hdr_value_str(req, SID_HDR, h, sizeof(h)) != ESP_OK ||
        !ws_sid_hdr_ok(h))
        return -1;
    return ws_sid_find(h, s_sess, MAX_SESSIONS);
}

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void lim_ip(httpd_req_t *req, uint8_t out[16], uint8_t key[16])
{
    ipu_addr_t ip;
    memset(out, 0, 16);
    if (access_req_ip(req, &ip))
        memcpy(out, ip.a, 16);
    ws_key(out, key);
}

bool access_same_origin(httpd_req_t *req)
{
    char origin[96] = "", host[80] = "";
    size_t ol = httpd_req_get_hdr_value_len(req, "Origin");
    if (ol == 0)
        return true;
    if (ol >= sizeof(origin) || httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) != ESP_OK)
        return false;
    httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host));
    return ws_same_origin(origin, host);
}

// 1 = ok, 0 = refused (401), -1 = too many tries (429, *wait set). *by_cookie: the proof was the session cookie.
static int authed(httpd_req_t *req, bool *by_cookie, uint32_t *wait)
{
    *by_cookie = false;
    if (!accessCfg.authEn || !accessCfg.pass[0])
        return 1;
    if (cookie_ok(req))
    {
        *by_cookie = true;
        return 1;
    }
    if (hdr_slot(req) >= 0) // by_cookie stays false: no Origin check needed (see gate)
        return 1;
    if (httpd_req_get_hdr_value_len(req, "Authorization") == 0)
        return 0; // nothing to check, nothing to count
    uint8_t ip[16], key[16];
    lim_ip(req, ip, key);
    if ((*wait = ws_wait_s(&s_lim, ip, key, now_ms())) > 0)
        return -1;
    int b = basic_ok(req);
    if (b > 0)
    {
        ws_ok(&s_lim, ip, key, now_ms());
        return 1;
    }
    if (b < 0)
        ws_fail(&s_lim, ip, key, now_ms());
    return 0;
}

typedef struct
{
    esp_err_t (*fn)(httpd_req_t *);
    void *ctx;
    unsigned svc;
    bool pub;
    bool ws;
} wrap_t;

static esp_err_t gate(httpd_req_t *req)
{
    wrap_t *w = (wrap_t *)req->user_ctx;
    // WebSocket frames after the handshake carry no headers: only the handshake (HTTP_GET) is checked
    bool is_frame = w->ws && req->method != HTTP_GET;
    if (!is_frame)
    {
        ipu_addr_t ip;
        if (!access_ip_allowed(access_req_ip(req, &ip) ? &ip : NULL, w->svc))
        {
            httpd_resp_set_status(req, "403 Forbidden");
            httpd_resp_set_type(req, "text/plain");
            return httpd_resp_sendstr(req, "Forbidden");
        }
        if (!w->pub)
        {
            bool by_cookie;
            uint32_t wait = 0;
            int a = authed(req, &by_cookie, &wait);
            if (a < 0)
            {
                char ra[12];
                snprintf(ra, sizeof(ra), "%u", (unsigned)wait);
                httpd_resp_set_status(req, "429 Too Many Requests");
                httpd_resp_set_hdr(req, "Retry-After", ra);
                httpd_resp_set_type(req, "text/plain");
                return httpd_resp_sendstr(req, "Too many attempts");
            }
            if (!a)
            {
                httpd_resp_set_status(req, "401 Unauthorized");
                httpd_resp_set_type(req, "text/plain");
                return httpd_resp_sendstr(req, "Unauthorized");
            }
            // a browser session must not be driven by another site (CSRF); Basic / no login carry no ambient credential
            if (by_cookie && req->method != HTTP_GET && !access_same_origin(req))
            {
                httpd_resp_set_status(req, "403 Forbidden");
                httpd_resp_set_type(req, "text/plain");
                return httpd_resp_sendstr(req, "Forbidden");
            }
        }
    }
    req->user_ctx = w->ctx;
    esp_err_t r = w->fn(req);
    req->user_ctx = w;
    return r;
}

static esp_err_t reg(httpd_handle_t server, const httpd_uri_t *u, bool pub)
{
    wrap_t *w = calloc(1, sizeof(*w));
    if (!w)
        return ESP_ERR_NO_MEM;
    w->fn = u->handler;
    w->ctx = u->user_ctx;
    w->svc = ACC_SVC_WEB;
    w->pub = pub;
    w->ws = u->is_websocket;
    httpd_uri_t c = *u;
    c.handler = gate;
    c.user_ctx = w;
    return httpd_register_uri_handler(server, &c);
}

esp_err_t access_register(httpd_handle_t server, const httpd_uri_t *u) { return reg(server, u, false); }
esp_err_t access_register_public(httpd_handle_t server, const httpd_uri_t *u) { return reg(server, u, true); }

/* ---------- /login, /logout ---------- */

static void url_decode(char *s)
{
    char *o = s;
    for (; *s; s++, o++)
    {
        if (*s == '+')
            *o = ' ';
        else if (*s == '%' && s[1] && s[2])
        {
            char h[3] = {s[1], s[2], 0};
            *o = (char)strtol(h, NULL, 16);
            s += 2;
        }
        else
            *o = *s;
    }
    *o = 0;
}

static bool form_val(const char *body, const char *key, char *out, size_t max)
{
    size_t kl = strlen(key);
    for (const char *p = body; p && *p;)
    {
        if (!strncmp(p, key, kl) && p[kl] == '=')
        {
            const char *v = p + kl + 1;
            size_t l = strcspn(v, "&");
            strlcpy(out, v, l + 1 < max ? l + 1 : max);
            url_decode(out);
            return true;
        }
        p = strchr(p, '&');
        if (p)
            p++;
    }
    return false;
}

// token mode (#443): JSON replies for fetch() in an iframe; cookie mode: today's redirects
static esp_err_t login_reply(httpd_req_t *req, bool tok, const char *status, const char *json, const char *loc)
{
    httpd_resp_set_status(req, tok ? status : "303 See Other");
    if (!tok)
    {
        httpd_resp_set_hdr(req, "Location", loc);
        return httpd_resp_send(req, NULL, 0);
    }
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, json);
}

static esp_err_t login_post(httpd_req_t *req)
{
    if (!access_same_origin(req)) // login CSRF (token mode too)
    {
        httpd_resp_set_status(req, "403 Forbidden");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_sendstr(req, "Forbidden");
    }
    char body[200] = {0};
    int n = httpd_req_recv(req, body, req->content_len < sizeof(body) - 1 ? req->content_len : sizeof(body) - 1);
    if (n < 0)
        body[0] = 0;
    char u[64] = "", p[64] = "", mode[8] = "";
    form_val(body, "mode", mode, sizeof(mode));
    const bool tok = !strcmp(mode, "token");
    uint8_t lip[16], lkey[16];
    lim_ip(req, lip, lkey);
    uint32_t wait = ws_wait_s(&s_lim, lip, lkey, now_ms());
    if (wait > 0)
    {
        char ra[12];
        snprintf(ra, sizeof(ra), "%u", (unsigned)wait);
        if (tok)
            httpd_resp_set_hdr(req, "Retry-After", ra);
        return login_reply(req, tok, "429 Too Many Requests", "{\"error\":\"wait\"}", "/login?e=2");
    }
    form_val(body, "username", u, sizeof(u));
    form_val(body, "password", p, sizeof(p));
    if (!check_pass(u, p))
    {
        ESP_LOGW(TAG, "login failed");
        ws_fail(&s_lim, lip, lkey, now_ms()); // rate limit instead of a sleep: the httpd task serves everybody
        return login_reply(req, tok, "401 Unauthorized", "{\"error\":\"login\"}", "/login?e=1");
    }
    ws_ok(&s_lim, lip, lkey, now_ms());
    uint8_t r[16];
    esp_fill_random(r, sizeof(r));
    char *sid = s_sess[s_sess_next++ % MAX_SESSIONS];
    hex(r, sizeof(r), sid);
    if (tok) // no cookie: the page keeps the id (sessionStorage) and sends it as X-XZG-Session
    {
        char js[48];
        snprintf(js, sizeof(js), "{\"sid\":\"%s\"}", sid);
        return login_reply(req, true, "200 OK", js, NULL);
    }
    char ck[96];
    snprintf(ck, sizeof(ck), COOKIE "=%s; Path=/; HttpOnly; SameSite=Strict", sid);
    httpd_resp_set_hdr(req, "Set-Cookie", ck);
    return login_reply(req, false, NULL, NULL, "/");
}

static esp_err_t logout(httpd_req_t *req)
{
    int i = cookie_slot(req);
    if (i >= 0)
        s_sess[i][0] = 0;
    httpd_resp_set_hdr(req, "Set-Cookie", COOKIE "=; Path=/; Max-Age=0");
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/login");
    return httpd_resp_send(req, NULL, 0);
}

// POST /logout (#443): ends the X-XZG-Session session (and the cookie one, if sent). JSON, no redirect.
static esp_err_t logout_post(httpd_req_t *req)
{
    if (!access_same_origin(req))
    {
        httpd_resp_set_status(req, "403 Forbidden");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_sendstr(req, "Forbidden");
    }
    int i = hdr_slot(req);
    if (i >= 0)
        s_sess[i][0] = 0;
    if ((i = cookie_slot(req)) >= 0)
        s_sess[i][0] = 0;
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{}");
}

esp_err_t access_init(httpd_handle_t server)
{
    static const httpd_uri_t lp = {.uri = "/login", .method = HTTP_POST, .handler = login_post};
    static const httpd_uri_t lo = {.uri = "/logout", .method = HTTP_GET, .handler = logout};
    static const httpd_uri_t lop = {.uri = "/logout", .method = HTTP_POST, .handler = logout_post};
    esp_err_t e = access_register_public(server, &lp);
    e = e ? e : access_register_public(server, &lo);
    return e ? e : access_register_public(server, &lop);
}
