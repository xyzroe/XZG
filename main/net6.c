// IPv6 module, see net6.h and docs/IPV6.md
#include "net6.h"

#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif_net_stack.h"
#include "lwip/dns.h"
#include "lwip/ip6_addr.h"
#include "lwip/nd6.h"
#include "lwip/netif.h"
#include "lwip/priv/nd6_priv.h"
#if LWIP_IPV6_DHCP6
#include "lwip/dhcp6.h"
#endif
#include "lwip_default_hooks.h"
#include "wifi.h"

extern SysVarsStruct vars;
static const char *TAG = "net6";

enum
{
    K_ETH,
    K_WIFI,
    K_AP,
    K_N
};
static const char *const KNAME[K_N] = {"eth", "wifi", "ap"};

// Per interface state. Written in the tcpip thread (apply_cb) and read by the lwIP hooks there; the app side only reads
// `en`/`nif` which are set once.
typedef struct
{
    esp_netif_t *en;
    struct netif *nif;
    uint8_t mode;
    bool st;       // static address valid
    uint8_t bits;  // static prefix length
    ip6_addr_t sa; // static address
    bool has_gw;
    ip6_addr_t gw;
} ifst_t;
static ifst_t s_if[K_N];

typedef struct
{
    bool used;
    ipu_addr_t pfx;
    uint8_t bits;
    struct netif *nif;
    bool has_via;
    ip6_addr_t via;
} route_t;
static route_t s_rt[NET6_MAX_ROUTES];

static void to_ip6(const ipu_addr_t *u, ip6_addr_t *a)
{
    memset(a, 0, sizeof(*a));
    memcpy(a->addr, u->a, 16);
}

static void from_ip6(const ip6_addr_t *a, ipu_addr_t *u) { memcpy(u->a, a->addr, 16); }

static bool ip6_in(const ip6_addr_t *a, const ip6_addr_t *net, uint8_t bits)
{
    ipu_addr_t x, y;
    from_ip6(a, &x);
    from_ip6(net, &y);
    return ipu_same_prefix(&x, &y, bits);
}

static int kind_of(esp_netif_t *n)
{
    for (int i = 0; i < K_N; i++)
        if (s_if[i].en && s_if[i].en == n)
            return i;
    return -1;
}

static int kind_for_new(esp_netif_t *n, const Net6IfCfg *cfg)
{
    int k = kind_of(n);
    if (k >= 0)
        return k;
    if (!cfg)
        return K_AP;
    return cfg == &networkCfg.wifi6 ? K_WIFI : K_ETH;
}

/* ---------- lwIP hooks (tcpip thread) ---------- */

struct netif *lwip_hook_ip6_route(const ip6_addr_t *src, const ip6_addr_t *dest)
{
    (void)src;
    for (int i = 0; i < NET6_MAX_ROUTES; i++)
    {
        route_t *r = &s_rt[i];
        ipu_addr_t d;
        from_ip6(dest, &d);
        if (r->used && r->nif && netif_is_up(r->nif) && netif_is_link_up(r->nif) && ipu_same_prefix(&d, &r->pfx, r->bits))
            return r->nif;
    }
    // a static prefix longer/shorter than /64: lwIP only compares /64 with the interface addresses
    for (int k = 0; k < K_N; k++)
    {
        ifst_t *s = &s_if[k];
        if (s->st && s->nif && netif_is_up(s->nif) && netif_is_link_up(s->nif) && ip6_in(dest, &s->sa, s->bits))
            return s->nif;
    }
    return NULL; // lwIP: on-link /64, RA routers, then the default netif (whose static gateway comes from the hook below)
}

const ip6_addr_t *lwip_hook_nd6_get_gw(struct netif *netif, const ip6_addr_t *dest)
{
    for (int i = 0; i < NET6_MAX_ROUTES; i++)
    {
        route_t *r = &s_rt[i];
        ipu_addr_t d;
        from_ip6(dest, &d);
        if (r->used && r->nif == netif && ipu_same_prefix(&d, &r->pfx, r->bits))
            return r->has_via ? &r->via : dest;
    }
    for (int k = 0; k < K_N; k++)
    {
        ifst_t *s = &s_if[k];
        if (s->nif != netif || !s->st)
            continue;
        if (ip6_in(dest, &s->sa, s->bits))
            return dest; // on-link by the configured prefix
        if (s->has_gw)
            return &s->gw;
    }
    return NULL;
}

// IPv6-only network: no interface (AP aside) has IPv4, but one has a routable IPv6 address -> ask AAAA first.
static bool v6_only(void)
{
    bool has6 = false;
    struct netif *n;
    NETIF_FOREACH(n)
    {
        if (!netif_is_up(n) || !netif_is_link_up(n) || n == s_if[K_AP].nif || (n->flags & NETIF_FLAG_ETHARP) == 0)
            continue; // loopback has no ETHARP flag
        if (!ip4_addr_isany_val(*netif_ip4_addr(n)))
            return false;
        for (int i = 0; i < LWIP_IPV6_NUM_ADDRESSES; i++)
            if (ip6_addr_ispreferred(netif_ip6_addr_state(n, i)) && !ip6_addr_islinklocal(netif_ip6_addr(n, i)))
                has6 = true;
    }
    return has6;
}

int lwip_hook_dns_external_resolve(const char *name, ip_addr_t *addr, dns_found_callback found, void *callback_arg,
                                   u8_t addrtype, err_t *err)
{
    static bool busy;
    if (busy || addrtype != LWIP_DNS_ADDRTYPE_IPV4_IPV6 || !v6_only())
        return 0;
    busy = true;
    *err = dns_gethostbyname_addrtype(name, addr, found, callback_arg, LWIP_DNS_ADDRTYPE_IPV6_IPV4);
    busy = false;
    return 1;
}

/* ---------- apply (tcpip thread) ---------- */

typedef struct
{
    int k;
    bool en;
    Net6IfCfg cfg; // mode NET6_LLONLY for the AP
} apply_t;

static esp_err_t apply_cb(void *ctx)
{
    apply_t *a = ctx;
    ifst_t *s = &s_if[a->k];
    struct netif *nif = s->nif;
    if (!nif)
        return ESP_FAIL;
    uint8_t mode = a->en ? a->cfg.mode : NET6_LLONLY;
    s->mode = mode;
#if LWIP_IPV6_AUTOCONFIG
    netif_set_ip6_autoconfig_enabled(nif, a->en && mode == NET6_AUTO);
#endif
#if LWIP_IPV6_DHCP6
    if (a->en && mode == NET6_AUTO)
        dhcp6_enable_stateless(nif); // answers come after an RA with the O flag
    else
        dhcp6_disable(nif);
#endif
    if (!a->en || mode != NET6_STATIC)
    {
        s->st = s->has_gw = false;
        return ESP_OK;
    }
    ipu_addr_t u;
    int bits;
    if (ipu_parse_ifaddr6(a->cfg.addr, &u, &bits))
    {
        ip6_addr_t ip;
        to_ip6(&u, &ip);
        s8_t idx = -1;
        if (netif_get_ip6_addr_match(nif, &ip) < 0 && netif_add_ip6_address(nif, &ip, &idx) != ERR_OK)
            ESP_LOGW(TAG, "%s: no free address slot", KNAME[a->k]);
        s->sa = ip;
        s->bits = (uint8_t)bits;
        s->st = true;
    }
    else
    {
        s->st = false;
        if (a->cfg.addr[0])
            ESP_LOGW(TAG, "%s: bad static address '%s'", KNAME[a->k], a->cfg.addr);
    }
    s->has_gw = false;
    if (a->cfg.gw[0] && ipu_parse(a->cfg.gw, &u) && !ipu_is_v4(&u))
    {
        to_ip6(&u, &s->gw);
        ip6_addr_assign_zone(&s->gw, IP6_UNICAST, nif);
        s->has_gw = true;
    }
    if (a->cfg.dns[0] && ipu_parse(a->cfg.dns, &u) && !ipu_is_v4(&u))
    {
        ip_addr_t d;
        memset(&d, 0, sizeof(d));
        IP_SET_TYPE_VAL(d, IPADDR_TYPE_V6);
        to_ip6(&u, ip_2_ip6(&d));
        if (ipu_is_linklocal(&u))
            ip6_addr_assign_zone(ip_2_ip6(&d), IP6_UNICAST, nif);
        dns_setserver(DNS_MAX_SERVERS - 1, &d); // last slot: IPv4 DNS 1/2 keep slots 0/1
    }
    return ESP_OK;
}

void net6_link_up(esp_netif_t *n, const Net6IfCfg *cfg)
{
    if (!n)
        return;
    int k = kind_for_new(n, cfg);
    s_if[k].en = n;
    s_if[k].nif = esp_netif_get_netif_impl(n);
    apply_t a = {.k = k, .en = networkCfg.ip6En};
    if (cfg)
        a.cfg = *cfg;
    else
        a.cfg.mode = NET6_LLONLY;
    if (a.en)
        esp_netif_create_ip6_linklocal(n);
    esp_netif_tcpip_exec(apply_cb, &a);
    ESP_LOGI(TAG, "%s: %s", KNAME[k],
             !a.en ? "IPv6 off" : a.cfg.mode == NET6_STATIC ? "static" : a.cfg.mode == NET6_AUTO ? "auto (SLAAC, DHCPv6)" : "link-local");
}

/* ---------- queries (app tasks) ---------- */

bool net6_netif_has_addr(esp_netif_t *n, bool global_only)
{
    if (!n || !networkCfg.ip6En)
        return false;
    esp_ip6_addr_t a[LWIP_IPV6_NUM_ADDRESSES];
    int c = esp_netif_get_all_preferred_ip6(n, a);
    for (int i = 0; i < c; i++)
        if (!global_only || esp_netif_ip6_get_addr_type(&a[i]) != ESP_IP6_ADDR_IS_LINK_LOCAL)
            return true;
    return false;
}

bool net6_netif_usable(esp_netif_t *n)
{
    if (!n || !esp_netif_is_netif_up(n))
        return false;
    esp_netif_ip_info_t ip = {0};
    if (esp_netif_get_ip_info(n, &ip) == ESP_OK && ip.ip.addr)
        return true;
    return net6_netif_has_addr(n, true); // link-local alone is no network (it would also take the fallback AP away)
}

bool net6_any_usable(void)
{
    return net6_netif_usable(s_if[K_ETH].en) || net6_netif_usable(s_if[K_WIFI].en);
}

bool net6_peer_is_local(const ipu_addr_t *peer)
{
    if (!ipu_is_global6(peer))
        return true; // IPv4, link-local, ULA, loopback
    for (int i = 0; i < NET6_MAX_ROUTES; i++)
        if (s_rt[i].used && ipu_same_prefix(peer, &s_rt[i].pfx, s_rt[i].bits))
            return true;
    for (int k = 0; k < K_N; k++)
    {
        if (!s_if[k].en)
            continue;
        esp_ip6_addr_t a[LWIP_IPV6_NUM_ADDRESSES];
        int c = esp_netif_get_all_ip6(s_if[k].en, a);
        for (int i = 0; i < c; i++)
        {
            ipu_addr_t m;
            memcpy(m.a, a[i].addr, 16);
            if (!ipu_is_global6(&m))
                continue;
            ipu_addr_t sa;
            from_ip6(&s_if[k].sa, &sa);
            int bits = (s_if[k].st && memcmp(sa.a, m.a, 16) == 0) ? s_if[k].bits : 64;
            if (ipu_same_prefix(peer, &m, bits))
                return true;
        }
    }
    return false;
}

static int addr_rank(const ipu_addr_t *u) { return ipu_is_global6(u) ? 3 : ipu_is_ula(u) ? 2 : ipu_is_linklocal(u) ? 1 : 0; }

bool net6_netif_best_addr(esp_netif_t *n, char *out, size_t len)
{
    out[0] = 0;
    if (!n || !networkCfg.ip6En)
        return false;
    esp_ip6_addr_t a[LWIP_IPV6_NUM_ADDRESSES];
    int c = esp_netif_get_all_preferred_ip6(n, a), best = -1, br = 0;
    for (int i = 0; i < c; i++)
    {
        ipu_addr_t u;
        memcpy(u.a, a[i].addr, 16);
        int r = addr_rank(&u);
        if (r > br)
        {
            br = r;
            best = i;
        }
    }
    if (best < 0)
        return false;
    ipu_addr_t u;
    memcpy(u.a, a[best].addr, 16);
    ipu_ntop(&u, out, len);
    return true;
}

/* ---------- status ---------- */

typedef struct
{
    int k;
    int n;
    struct
    {
        ip6_addr_t a;
        u8_t st;
    } ad[LWIP_IPV6_NUM_ADDRESSES];
    int nr;
    ip6_addr_t rt[LWIP_ND6_NUM_ROUTERS];
    ip_addr_t dns[DNS_MAX_SERVERS];
} snap_t;

static esp_err_t snap_cb(void *ctx)
{
    snap_t *s = ctx;
    struct netif *nif = s_if[s->k].nif;
    s->n = s->nr = 0;
    for (int i = 0; nif && i < LWIP_IPV6_NUM_ADDRESSES; i++)
    {
        u8_t st = netif_ip6_addr_state(nif, i);
        if (!ip6_addr_isinvalid(st))
        {
            s->ad[s->n].a = *netif_ip6_addr(nif, i);
            s->ad[s->n++].st = st;
        }
    }
    for (int i = 0; nif && i < LWIP_ND6_NUM_ROUTERS; i++)
    {
        struct nd6_neighbor_cache_entry *ne = default_router_list[i].neighbor_entry;
        if (ne && ne->netif == nif)
            s->rt[s->nr++] = ne->next_hop_address;
    }
    for (int i = 0; i < DNS_MAX_SERVERS; i++)
        s->dns[i] = *dns_getserver(i);
    return ESP_OK;
}

void net6_status_json(cJSON *obj)
{
    cJSON *o = cJSON_AddObjectToObject(obj, "ip6");
    if (!o)
        return;
    cJSON_AddBoolToObject(o, "en", networkCfg.ip6En);
    snap_t *s = calloc(1, sizeof(*s));
    if (!s)
        return;
    char b[INET6_ADDRSTRLEN + 8];
    for (int k = 0; k < K_N; k++)
    {
        if (!s_if[k].en)
            continue;
        s->k = k;
        esp_netif_tcpip_exec(snap_cb, s);
        cJSON *i = cJSON_AddObjectToObject(o, KNAME[k]);
        cJSON_AddNumberToObject(i, "mode", s_if[k].mode);
        cJSON *arr = cJSON_AddArrayToObject(i, "addr");
        for (int j = 0; j < s->n; j++)
        {
            ipu_addr_t u;
            from_ip6(&s->ad[j].a, &u);
            ipu_ntop(&u, b, sizeof(b));
            cJSON *e = cJSON_CreateObject();
            cJSON_AddStringToObject(e, "a", b);
            if (s_if[k].st && ip6_addr_zoneless_eq(&s->ad[j].a, &s_if[k].sa))
                cJSON_AddNumberToObject(e, "len", s_if[k].bits);
            cJSON_AddStringToObject(e, "t", ipu_is_linklocal(&u) ? "ll" : ipu_is_ula(&u) ? "ula" : "gua");
            u8_t st = s->ad[j].st;
            cJSON_AddStringToObject(e, "st", ip6_addr_ispreferred(st) ? "ok" : ip6_addr_istentative(st) ? "dad" : ip6_addr_isduplicated(st) ? "dup" : "old");
            cJSON_AddItemToArray(arr, e);
        }
        cJSON *gw = cJSON_AddArrayToObject(i, "gw");
        for (int j = 0; j < s->nr; j++)
        {
            ipu_addr_t u;
            from_ip6(&s->rt[j], &u);
            cJSON_AddItemToArray(gw, cJSON_CreateString(ipu_ntop(&u, b, sizeof(b))));
        }
        if (s_if[k].has_gw)
        {
            ipu_addr_t u;
            from_ip6(&s_if[k].gw, &u);
            cJSON_AddItemToArray(gw, cJSON_CreateString(ipu_ntop(&u, b, sizeof(b))));
        }
    }
    if (!s_if[K_ETH].en && !s_if[K_WIFI].en)
        snap_cb(s); // DNS only; safe enough: plain copy of three addresses
    cJSON *dns = cJSON_AddArrayToObject(o, "dns");
    for (int i = 0; i < DNS_MAX_SERVERS; i++)
        if (!ip_addr_isany_val(s->dns[i]))
            cJSON_AddItemToArray(dns, cJSON_CreateString(ipaddr_ntoa_r(&s->dns[i], b, sizeof(b))));
    free(s);
}

/* ---------- resolve ---------- */

static void fill_sa(const ipu_addr_t *u, uint16_t port, struct sockaddr_storage *out, socklen_t *len)
{
    memset(out, 0, sizeof(*out));
    if (ipu_is_v4(u))
    {
        struct sockaddr_in *a = (struct sockaddr_in *)out;
        a->sin_family = AF_INET;
        a->sin_port = htons(port);
        a->sin_addr.s_addr = ipu_v4_be(u);
        *len = sizeof(*a);
        return;
    }
    struct sockaddr_in6 *a = (struct sockaddr_in6 *)out;
    a->sin6_family = AF_INET6;
    a->sin6_port = htons(port);
    memcpy(&a->sin6_addr, u->a, 16);
    if (ipu_is_linklocal(u))
    {
        esp_netif_t *d = esp_netif_get_default_netif();
        a->sin6_scope_id = d ? (u32_t)esp_netif_get_netif_impl_index(d) : 0;
    }
    *len = sizeof(*a);
}

int net6_resolve(const char *host, uint16_t port, int socktype, struct sockaddr_storage *out, socklen_t *len)
{
    ipu_addr_t u;
    if (!host || !host[0])
        return -1;
    if (ipu_parse(host, &u))
    {
        fill_sa(&u, port, out, len);
        return 0;
    }
    struct addrinfo hints = {.ai_family = AF_UNSPEC, .ai_socktype = socktype}, *res = NULL;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res)
        return -1;
    int r = -1;
    if (ipu_from_sockaddr(&u, res->ai_addr))
    {
        fill_sa(&u, port, out, len);
        r = 0;
    }
    freeaddrinfo(res);
    return r;
}

/* ---------- multicast, routes ---------- */

esp_err_t net6_join_group(esp_netif_t *n, const char *group)
{
    esp_ip6_addr_t a;
    if (!n || esp_netif_str_to_ip6(group, &a) != ESP_OK)
        return ESP_ERR_INVALID_ARG;
    return esp_netif_join_ip6_multicast_group(n, &a);
}

esp_err_t net6_leave_group(esp_netif_t *n, const char *group)
{
    esp_ip6_addr_t a;
    if (!n || esp_netif_str_to_ip6(group, &a) != ESP_OK)
        return ESP_ERR_INVALID_ARG;
    return esp_netif_leave_ip6_multicast_group(n, &a);
}

esp_err_t net6_route_add(const char *prefix, uint8_t len, esp_netif_t *n, const char *via)
{
    ipu_addr_t p, v;
    if (!n || len > 128 || !ipu_parse(prefix, &p) || ipu_is_v4(&p) || (via && (!ipu_parse(via, &v) || ipu_is_v4(&v))))
        return ESP_ERR_INVALID_ARG;
    for (int i = 0; i < NET6_MAX_ROUTES; i++)
        if (!s_rt[i].used)
        {
            route_t r = {.used = false, .pfx = p, .bits = len, .nif = esp_netif_get_netif_impl(n), .has_via = via != NULL};
            ipu_mask(&r.pfx, len);
            if (via)
            {
                to_ip6(&v, &r.via);
                ip6_addr_assign_zone(&r.via, IP6_UNICAST, r.nif);
            }
            s_rt[i] = r;
            s_rt[i].used = true; // last: the hooks only look at used entries
            return ESP_OK;
        }
    return ESP_ERR_NO_MEM;
}

void net6_route_clear(void)
{
    for (int i = 0; i < NET6_MAX_ROUTES; i++)
        s_rt[i].used = false;
}

/* ---------- validation, events ---------- */

static const char *check_if(const Net6IfCfg *c)
{
    ipu_addr_t u;
    int bits;
    if (c->mode != NET6_STATIC)
        return NULL;
    if (!ipu_parse_ifaddr6(c->addr, &u, &bits))
        return "IPv6: static address must look like 2001:db8::10/64";
    if (c->gw[0] && (!ipu_parse(c->gw, &u) || ipu_is_v4(&u) || ipu_is_multicast(&u)))
        return "IPv6: bad gateway";
    if (c->dns[0] && (!ipu_parse(c->dns, &u) || ipu_is_v4(&u) || ipu_is_multicast(&u)))
        return "IPv6: bad DNS server";
    return NULL;
}

const char *net6_validate(const NetworkConfigStruct *c)
{
    const char *e = check_if(&c->eth6);
    return e ? e : check_if(&c->wifi6);
}

static void got_ip6(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    ip_event_got_ip6_t *e = data;
    int k = kind_of(e->esp_netif);
    ESP_LOGI(TAG, "%s: address " IPV6STR, k >= 0 ? KNAME[k] : "?", IPV62STR(e->ip6_info.ip));
    if (k == K_WIFI && !vars.connectedWifi && esp_netif_ip6_get_addr_type(&e->ip6_info.ip) != ESP_IP6_ADDR_IS_LINK_LOCAL)
    {
        vars.connectedWifi = true; // IPv6-only Wi-Fi: no IPv4 lease will ever come
        wifi_network_up();
    }
}

void net6_init(void)
{
    esp_event_handler_register(IP_EVENT, IP_EVENT_GOT_IP6, got_ip6, NULL);
}
