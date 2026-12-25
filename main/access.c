#include "access.h"
#include "const/keys.h"
#include "config.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "psa/crypto.h"
#include "lwip/sockets.h"
#include <stdlib.h>
#include <string.h>

#define TAG "access"
#define MAX_RULES 16
#define MAX_SESSIONS 4
#define COOKIE "xzg_sid"

AccessConfigStruct accessCfg;

typedef struct
{
    uint32_t net, mask; // host order
} rule_t;

static rule_t s_allow[MAX_RULES], s_deny[MAX_RULES];
static int s_nallow, s_ndeny;
static char s_sess[MAX_SESSIONS][33];
static int s_sess_next;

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
    cJSON_AddBoolToObject(obj, "accSvcWs", c->svc & ACC_SVC_WS);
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

static bool parse_rule(const char *t, rule_t *r)
{
    char buf[40];
    strlcpy(buf, t, sizeof(buf));
    int bits = 32;
    char *sl = strchr(buf, '/');
    if (sl)
    {
        *sl = 0;
        bits = atoi(sl + 1);
        if (bits < 0 || bits > 32)
            return false;
    }
    struct in_addr a;
    if (inet_aton(buf, &a) == 0)
        return false;
    r->mask = bits ? 0xFFFFFFFFu << (32 - bits) : 0;
    r->net = ntohl(a.s_addr) & r->mask;
    return true;
}

// Parses "a.b.c.d[/n]" separated by space , ; newline. Returns count, or -1 (bad entry copied to *bad).
static int parse_list(const char *s, rule_t *out, char *bad, size_t bsz)
{
    int n = 0;
    char tok[40];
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

static bool hit(const rule_t *r, int n, uint32_t ip)
{
    for (int i = 0; i < n; i++)
        if ((ip & r[i].mask) == r[i].net)
            return true;
    return false;
}

static bool allowed_with(const AccessConfigStruct *c, const rule_t *al, int nal, const rule_t *de, int nde, uint32_t ip,
                         unsigned svc)
{
    if (!c->listEn || !(c->svc & svc))
        return true;
    if (hit(de, nde, ip))
        return false;
    if (nal > 0 && !hit(al, nal, ip))
        return false;
    return true;
}

// ip_be == 0 means "not IPv4" (native IPv6): only blocked by a non-empty allow list
bool access_ip_allowed(uint32_t ip_be, unsigned svc)
{
    if (!accessCfg.listEn || !(accessCfg.svc & svc))
        return true;
    if (ip_be == 0)
        return s_nallow == 0;
    return allowed_with(&accessCfg, s_allow, s_nallow, s_deny, s_ndeny, ntohl(ip_be), svc);
}

bool access_fd_allowed(int fd, unsigned svc)
{
    struct sockaddr_storage ss;
    socklen_t l = sizeof(ss);
    uint32_t ip = 0;
    if (getpeername(fd, (struct sockaddr *)&ss, &l) == 0)
    {
        if (ss.ss_family == AF_INET)
            ip = ((struct sockaddr_in *)&ss)->sin_addr.s_addr;
        else if (ss.ss_family == AF_INET6)
        {
            const uint8_t *a = ((struct sockaddr_in6 *)&ss)->sin6_addr.s6_addr; // ::ffff:a.b.c.d
            static const uint8_t pre[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
            if (memcmp(a, pre, 12) == 0)
                memcpy(&ip, a + 12, 4);
        }
    }
    bool ok = access_ip_allowed(ip, svc);
    if (!ok)
        ESP_LOGW(TAG, "blocked connection (service %u)", svc);
    return ok;
}

uint32_t access_req_ip(httpd_req_t *req)
{
    int fd = httpd_req_to_sockfd(req);
    struct sockaddr_storage ss;
    socklen_t l = sizeof(ss);
    if (getpeername(fd, (struct sockaddr *)&ss, &l) != 0)
        return 0;
    if (ss.ss_family == AF_INET)
        return ((struct sockaddr_in *)&ss)->sin_addr.s_addr;
    if (ss.ss_family == AF_INET6)
    {
        const uint8_t *a = ((struct sockaddr_in6 *)&ss)->sin6_addr.s6_addr;
        static const uint8_t pre[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
        uint32_t ip = 0;
        if (memcmp(a, pre, 12) == 0)
            memcpy(&ip, a + 12, 4);
        return ip;
    }
    return 0;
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

const char *access_update_from_form(const cJSON *form, uint32_t reqIp)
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
    if (n.authEn && !n.pass[0])
        return "Set a password before enabling the login";
    n.listEn = fchk(form, "accListEn");
    const char *a = fstr(form, "accAllow"), *d = fstr(form, "accDeny");
    if (a)
        strlcpy(n.allow, a, sizeof(n.allow));
    if (d)
        strlcpy(n.deny, d, sizeof(n.deny));
    if (fstr(form, "accSvcWeb") || fstr(form, "accSvcBridge") || fstr(form, "accSvcWs") || fstr(form, "accSvcBle") || n.listEn)
    {
        // the checkboxes are disabled (absent from the form) while the list is off: keep the stored selection then
        n.svc = (fchk(form, "accSvcWeb") ? ACC_SVC_WEB : 0) | (fchk(form, "accSvcBridge") ? ACC_SVC_BRIDGE : 0) |
                (fchk(form, "accSvcWs") ? ACC_SVC_WS : 0) | (fchk(form, "accSvcBle") ? ACC_SVC_BLE : 0);
    }

    rule_t al[MAX_RULES], de[MAX_RULES];
    char bad[40] = "";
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
    if (reqIp && !allowed_with(&n, al, nal, de, nde, ntohl(reqIp), ACC_SVC_WEB))
        return "These lists would block your own address for the web interface";
    accessCfg = n;
    saveAccessConfig(&accessCfg);
    access_apply();
    return NULL;
}

// A backup may come from another network: its IP lists must not lock out the browser that restores it. The lists are
// kept, only their switch goes off. (A login without a password is ignored by authed(), a bad list by access_apply().)
const char *access_restore_check(cJSON *o, uint32_t reqIp)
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
            ok = allowed_with(n, al, nal, de, nde, ntohl(reqIp), ACC_SVC_WEB);
        else // IPv6, as access_ip_allowed()
            ok = !n->listEn || !(n->svc & ACC_SVC_WEB) || nal == 0;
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

static bool basic_ok(httpd_req_t *req)
{
    char h[200];
    if (httpd_req_get_hdr_value_str(req, "Authorization", h, sizeof(h)) != ESP_OK || strncasecmp(h, "Basic ", 6))
        return false;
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
        return false;
    *c = 0;
    return check_pass(dec, c + 1);
}

static bool cookie_ok(httpd_req_t *req)
{
    char h[160];
    if (httpd_req_get_hdr_value_str(req, "Cookie", h, sizeof(h)) != ESP_OK)
        return false;
    char *p = strstr(h, COOKIE "=");
    if (!p)
        return false;
    p += sizeof(COOKIE);
    for (int i = 0; i < MAX_SESSIONS; i++)
        if (s_sess[i][0] && strncmp(p, s_sess[i], 32) == 0)
            return true;
    return false;
}

static bool authed(httpd_req_t *req)
{
    return !accessCfg.authEn || !accessCfg.pass[0] || cookie_ok(req) || basic_ok(req);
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
        if (!access_ip_allowed(access_req_ip(req), w->svc))
        {
            httpd_resp_set_status(req, "403 Forbidden");
            httpd_resp_set_type(req, "text/plain");
            return httpd_resp_sendstr(req, "Forbidden");
        }
        if (!w->pub && !authed(req))
        {
            httpd_resp_set_status(req, "401 Unauthorized");
            httpd_resp_set_type(req, "text/plain");
            return httpd_resp_sendstr(req, "Unauthorized");
        }
    }
    req->user_ctx = w->ctx;
    esp_err_t r = w->fn(req);
    req->user_ctx = w;
    return r;
}

static unsigned svc_of(const char *uri)
{
    static const char *const ws[] = {"/connect", "/mdns", "/sc", "/gl", "/gpio", "/mt/*"};
    for (size_t i = 0; i < sizeof(ws) / sizeof(ws[0]); i++)
        if (!strcmp(uri, ws[i]))
            return ACC_SVC_WS;
    return ACC_SVC_WEB;
}

static esp_err_t reg(httpd_handle_t server, const httpd_uri_t *u, bool pub)
{
    wrap_t *w = calloc(1, sizeof(*w));
    if (!w)
        return ESP_ERR_NO_MEM;
    w->fn = u->handler;
    w->ctx = u->user_ctx;
    w->svc = svc_of(u->uri);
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

static esp_err_t login_post(httpd_req_t *req)
{
    char body[200] = {0};
    int n = httpd_req_recv(req, body, req->content_len < sizeof(body) - 1 ? req->content_len : sizeof(body) - 1);
    char u[64] = "", p[64] = "";
    if (n > 0)
    {
        form_val(body, "username", u, sizeof(u));
        form_val(body, "password", p, sizeof(p));
    }
    if (!check_pass(u, p))
    {
        ESP_LOGW(TAG, "login failed");
        vTaskDelay(pdMS_TO_TICKS(1000)); // slow down guessing
        httpd_resp_set_status(req, "303 See Other");
        httpd_resp_set_hdr(req, "Location", "/login?e=1");
        return httpd_resp_send(req, NULL, 0);
    }
    uint8_t r[16];
    esp_fill_random(r, sizeof(r));
    char *sid = s_sess[s_sess_next++ % MAX_SESSIONS];
    hex(r, sizeof(r), sid);
    char ck[96];
    snprintf(ck, sizeof(ck), COOKIE "=%s; Path=/; HttpOnly; SameSite=Strict", sid);
    httpd_resp_set_hdr(req, "Set-Cookie", ck);
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t logout(httpd_req_t *req)
{
    char h[160];
    if (httpd_req_get_hdr_value_str(req, "Cookie", h, sizeof(h)) == ESP_OK)
    {
        char *p = strstr(h, COOKIE "=");
        if (p)
            for (int i = 0; i < MAX_SESSIONS; i++)
                if (s_sess[i][0] && strncmp(p + sizeof(COOKIE), s_sess[i], 32) == 0)
                    s_sess[i][0] = 0;
    }
    httpd_resp_set_hdr(req, "Set-Cookie", COOKIE "=; Path=/; Max-Age=0");
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/login");
    return httpd_resp_send(req, NULL, 0);
}

esp_err_t access_init(httpd_handle_t server)
{
    static const httpd_uri_t lp = {.uri = "/login", .method = HTTP_POST, .handler = login_post};
    static const httpd_uri_t lo = {.uri = "/logout", .method = HTTP_GET, .handler = logout};
    esp_err_t e = access_register_public(server, &lp);
    return e ? e : access_register_public(server, &lo);
}
