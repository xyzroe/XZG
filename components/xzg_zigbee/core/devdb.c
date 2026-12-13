// Device database: in-memory table (PSRAM) + one JSON file per device (D7). Owned by the zb_core task.
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "zb_core_int.h"

static const char *TAG = "zb_db";
static zb_device_t **s_dev;
static uint16_t s_max, s_n;
#define ZB_DEVDB_CAP 400 // D10 upper bound of maxDevices
static char s_dir[64];

void zb_ieee_str(uint64_t ieee, char out[17]) { snprintf(out, 17, "%016llx", (unsigned long long)ieee); }

bool zb_ieee_parse(const char *s, uint64_t *out)
{
    if (!s)
        return false;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    uint64_t v = 0;
    int n = 0;
    for (; *s; s++) {
        if (*s == ':' || *s == '-')
            continue;
        int c = *s;
        int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        if (d < 0 || ++n > 16)
            return false;
        v = (v << 4) | d;
    }
    if (n != 16)
        return false;
    *out = v;
    return true;
}

static void mkdirs(const char *path)
{
    char p[112];
    snprintf(p, sizeof(p), "%s", path);
    for (char *c = p + 1; *c; c++)
        if (*c == '/') {
            *c = 0;
            mkdir(p, 0755);
            *c = '/';
        }
    mkdir(p, 0755);
}

void zb_devdb_set_max(uint16_t max_devices)
{
    s_max = max_devices < 1 ? 1 : max_devices > ZB_DEVDB_CAP ? ZB_DEVDB_CAP : max_devices;
}

void zb_devdb_init(const char *dir, uint16_t max_devices)
{
    snprintf(s_dir, sizeof(s_dir), "%s/dev", dir);
    mkdirs(s_dir);
    s_max = max_devices ? max_devices : 150;
    s_dev = zb_calloc(ZB_DEVDB_CAP, sizeof(*s_dev)); // capacity for the largest maxDevices: the limit changes live

    s_n = 0;
}

int zb_dev_count(void) { return s_n; }
zb_device_t *zb_dev_at(int i) { return (i >= 0 && i < s_n) ? s_dev[i] : NULL; }

zb_device_t *zb_dev_find(uint64_t ieee)
{
    for (int i = 0; i < s_n; i++)
        if (s_dev[i]->ieee == ieee)
            return s_dev[i];
    return NULL;
}

zb_device_t *zb_dev_find_nwk(uint16_t nwk)
{
    for (int i = 0; i < s_n; i++)
        if (s_dev[i]->nwk == nwk && !s_dev[i]->removed)
            return s_dev[i];
    return NULL;
}

zb_device_t *zb_devdb_add(uint64_t ieee, uint16_t nwk)
{
    zb_device_t *d = zb_dev_find(ieee);
    if (d)
        return d;
    if (!s_dev || s_n >= s_max)
        return NULL;
    d = zb_calloc(1, sizeof(*d));
    if (!d)
        return NULL;
    d->ieee = ieee;
    d->nwk = nwk;
    d->interview = ZB_IV_NEW;
    d->joined = zb_unix();
    d->active = true;
    s_dev[s_n++] = d;
    return d;
}

void zb_dev_free_eps(zb_device_t *d)
{
    for (int i = 0; i < d->n_ep; i++) {
        zb_free(d->ep[i].in);
        zb_free(d->ep[i].out);
        zb_free(d->ep[i].grp);
    }
    zb_free(d->ep);
    d->ep = NULL;
    d->n_ep = 0;
}

// Adds or updates an endpoint (the group list of a known endpoint is kept); returns it, NULL when out of memory.
zb_endpoint_t *zb_dev_set_ep(zb_device_t *d, uint8_t ep, uint16_t profile, uint16_t dev_id, const uint16_t *in, uint8_t n_in, const uint16_t *out, uint8_t n_out)
{
    zb_endpoint_t *e = NULL;
    for (int i = 0; i < d->n_ep; i++)
        if (d->ep[i].ep == ep)
            e = &d->ep[i];
    if (!e) {
        zb_endpoint_t *n = zb_calloc(d->n_ep + 1, sizeof(*n));
        if (!n)
            return NULL;
        if (d->n_ep)
            memcpy(n, d->ep, d->n_ep * sizeof(*n));
        zb_free(d->ep);
        d->ep = n;
        e = &d->ep[d->n_ep++];
    } else {
        zb_free(e->in);
        zb_free(e->out);
    }
    e->ep = ep;
    e->profile = profile;
    e->device_id = dev_id;
    e->n_in = n_in;
    e->n_out = n_out;
    e->in = n_in ? zb_malloc(n_in * 2) : NULL;
    e->out = n_out ? zb_malloc(n_out * 2) : NULL;
    if (e->in)
        memcpy(e->in, in, n_in * 2);
    if (e->out)
        memcpy(e->out, out, n_out * 2);
    return e;
}

static void path_for(uint64_t ieee, char *p, size_t n, const char *suffix)
{
    char s[17];
    zb_ieee_str(ieee, s);
    snprintf(p, n, "%s/%s.json%s", s_dir, s, suffix);
}

// ---- Zigbee groups of an endpoint (homed Endpoint::groups()) ----
bool zb_ep_group_has(const zb_endpoint_t *e, uint16_t id)
{
    for (int i = 0; e->grp && i < e->n_grp; i++)
        if (e->grp[i] == id)
            return true;
    return false;
}

void zb_ep_group_set(zb_endpoint_t *e, const uint16_t *ids, uint8_t n)
{
    zb_free(e->grp);
    e->grp = NULL;
    e->n_grp = 0;
    if (!n || !ids)
        return;
    e->grp = zb_malloc((size_t)n * 2);
    if (!e->grp)
        return;
    memcpy(e->grp, ids, (size_t)n * 2);
    e->n_grp = n;
}

int zb_ep_group_add(zb_endpoint_t *e, uint16_t id)
{
    if (zb_ep_group_has(e, id))
        return 1;
    uint16_t *n = zb_malloc(((size_t)e->n_grp + 1) * 2);
    if (!n)
        return -1;
    if (e->n_grp)
        memcpy(n, e->grp, (size_t)e->n_grp * 2);
    n[e->n_grp++] = id;
    zb_free(e->grp);
    e->grp = n;
    return 0;
}

int zb_ep_group_remove(zb_endpoint_t *e, uint16_t id)
{
    for (int i = 0; e->grp && i < e->n_grp; i++)
        if (e->grp[i] == id) {
            memmove(&e->grp[i], &e->grp[i + 1], (size_t)(e->n_grp - i - 1) * 2);
            if (!--e->n_grp)
                zb_ep_group_set(e, NULL, 0);
            return 1;
        }
    return 0;
}

void zb_devdb_remove(zb_device_t *d)
{
    zb_group_forget(d); // no running Groups cluster request may point at it any more
    char p[112];
    path_for(d->ieee, p, sizeof(p), "");
    unlink(p);
    for (int i = 0; i < s_n; i++)
        if (s_dev[i] == d) {
            memmove(&s_dev[i], &s_dev[i + 1], (s_n - i - 1) * sizeof(*s_dev));
            s_n--;
            break;
        }
    zb_dev_free_eps(d);
    if (d->options)
        cJSON_Delete(d->options);
    if (d->state)
        cJSON_Delete(d->state);
    zb_free(d);
}

static cJSON *u16_array(const uint16_t *v, int n)
{
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; i < n; i++)
        cJSON_AddItemToArray(a, cJSON_CreateNumber(v[i]));
    return a;
}

cJSON *zb_devdb_to_json(const zb_device_t *d)
{
    char s[17], h[9];
    cJSON *j = cJSON_CreateObject();
    zb_ieee_str(d->ieee, s);
    cJSON_AddStringToObject(j, "ieee", s);
    cJSON_AddNumberToObject(j, "nwk", d->nwk);
    cJSON_AddStringToObject(j, "name", d->name);
    cJSON_AddStringToObject(j, "manuf", d->manuf);
    cJSON_AddStringToObject(j, "model", d->model);
    cJSON_AddStringToObject(j, "fw", d->fw);
    cJSON_AddNumberToObject(j, "mc", d->manuf_code);
    cJSON_AddNumberToObject(j, "type", d->logical_type);
    cJSON_AddNumberToObject(j, "ps", d->power_source);
    cJSON_AddBoolToObject(j, "rx", d->rx_on_idle);
    cJSON_AddNumberToObject(j, "joined", d->joined);
    cJSON_AddNumberToObject(j, "iv", d->interview);
    snprintf(h, sizeof(h), "%08lx", (unsigned long)d->lib_hash);
    cJSON_AddStringToObject(j, "lib", d->lib_hash ? h : "");
    cJSON *eps = cJSON_AddArrayToObject(j, "ep");
    for (int i = 0; i < d->n_ep; i++) {
        const zb_endpoint_t *e = &d->ep[i];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "ep", e->ep);
        cJSON_AddNumberToObject(o, "p", e->profile);
        cJSON_AddNumberToObject(o, "d", e->device_id);
        cJSON_AddItemToObject(o, "in", u16_array(e->in, e->n_in));
        cJSON_AddItemToObject(o, "out", u16_array(e->out, e->n_out));
        if (e->n_grp)
            cJSON_AddItemToObject(o, "g", u16_array(e->grp, e->n_grp)); // Zigbee groups of the endpoint
        cJSON_AddItemToArray(eps, o);
    }
    cJSON_AddItemToObject(j, "opt", d->options ? cJSON_Duplicate(d->options, 1) : cJSON_CreateObject());
    if (d->state && d->state->child) // last state, restored after a reboot (stage 2)
        cJSON_AddItemToObject(j, "st", cJSON_Duplicate(d->state, 1));
    return j;
}

static int num(const cJSON *j, const char *k, int def)
{
    const cJSON *v = cJSON_GetObjectItem(j, k);
    return cJSON_IsNumber(v) ? v->valueint : def;
}
static double numd(const cJSON *j, const char *k)
{
    const cJSON *v = cJSON_GetObjectItem(j, k);
    return cJSON_IsNumber(v) ? v->valuedouble : 0;
}
static void str(const cJSON *j, const char *k, char *out, size_t n)
{
    const cJSON *v = cJSON_GetObjectItem(j, k);
    snprintf(out, n, "%s", cJSON_IsString(v) ? v->valuestring : "");
}
static uint8_t u16s(const cJSON *a, uint16_t *out, int max)
{
    int n = 0;
    const cJSON *x;
    cJSON_ArrayForEach(x, a) if (n < max && cJSON_IsNumber(x)) out[n++] = (uint16_t)x->valueint;
    return n;
}

bool zb_devdb_from_json(zb_device_t *d, const cJSON *j)
{
    char s[24];
    str(j, "ieee", s, sizeof(s));
    if (!zb_ieee_parse(s, &d->ieee))
        return false;
    d->nwk = num(j, "nwk", 0xFFFE);
    str(j, "name", d->name, sizeof(d->name));
    str(j, "manuf", d->manuf, sizeof(d->manuf));
    str(j, "model", d->model, sizeof(d->model));
    str(j, "fw", d->fw, sizeof(d->fw));
    d->manuf_code = num(j, "mc", 0);
    d->logical_type = num(j, "type", 2);
    d->power_source = num(j, "ps", 0);
    d->rx_on_idle = cJSON_IsTrue(cJSON_GetObjectItem(j, "rx"));
    d->joined = (uint32_t)numd(j, "joined");
    d->interview = num(j, "iv", ZB_IV_NEW);
    str(j, "lib", s, sizeof(s));
    d->lib_hash = s[0] ? (uint32_t)strtoul(s, NULL, 16) : 0;
    const cJSON *e;
    uint16_t in[64], out[64];
    cJSON_ArrayForEach(e, cJSON_GetObjectItem(j, "ep"))
    {
        uint8_t ni = u16s(cJSON_GetObjectItem(e, "in"), in, 64), no = u16s(cJSON_GetObjectItem(e, "out"), out, 64);
        zb_endpoint_t *pe = zb_dev_set_ep(d, num(e, "ep", 1), num(e, "p", 0x104), num(e, "d", 0), in, ni, out, no);
        uint16_t gr[64];
        uint8_t ng = u16s(cJSON_GetObjectItem(e, "g"), gr, 64);
        if (pe && ng)
            zb_ep_group_set(pe, gr, ng);
    }
    const cJSON *opt = cJSON_GetObjectItem(j, "opt");
    if (cJSON_IsObject(opt) && opt->child)
        d->options = cJSON_Duplicate(opt, 1);
    const cJSON *st = cJSON_GetObjectItem(j, "st");
    if (cJSON_IsObject(st) && st->child)
        d->state = cJSON_Duplicate(st, 1);
    return true;
}

esp_err_t zb_devdb_save(const zb_device_t *d)
{
    char p[96], t[100];
    path_for(d->ieee, p, sizeof(p), "");
    path_for(d->ieee, t, sizeof(t), ".tmp");
    cJSON *j = zb_devdb_to_json(d);
    char *txt = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (!txt)
        return ESP_ERR_NO_MEM;
    FILE *f = fopen(t, "w");
    size_t len = strlen(txt), w = 0;
    if (f) {
        w = fwrite(txt, 1, len, f);
        fclose(f);
    }
    cJSON_free(txt);
    if (!f || w != len) {
        ZB_LOGE(TAG, "write %s failed (%d)", t, errno);
        unlink(t);
        return ESP_FAIL;
    }
    unlink(p); // LittleFS rename does not replace on all versions
    if (rename(t, p)) {
        ZB_LOGE(TAG, "rename %s failed (%d)", t, errno);
        return ESP_FAIL;
    }
    return ESP_OK;
}

static zb_device_t *load_file(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > 16384) {
        fclose(f);
        return NULL;
    }
    char *b = zb_malloc(n + 1);
    size_t r = b ? fread(b, 1, n, f) : 0;
    fclose(f);
    if (!b)
        return NULL;
    b[r] = 0;
    cJSON *j = cJSON_Parse(b);
    zb_free(b);
    if (!j)
        return NULL;
    zb_device_t *d = zb_calloc(1, sizeof(*d));
    if (d && !zb_devdb_from_json(d, j)) {
        zb_dev_free_eps(d);
        zb_free(d);
        d = NULL;
    }
    cJSON_Delete(j);
    return d;
}

int zb_devdb_load(void)
{
    DIR *dir = opendir(s_dir);
    if (!dir)
        return 0;
    struct dirent *de;
    char p[112];
    int bad = 0;
    while ((de = readdir(dir))) {
        size_t l = strlen(de->d_name);
        if (l < 6 || strcmp(de->d_name + l - 5, ".json"))
            continue;
        if (l > 40)
            continue;
        snprintf(p, sizeof(p), "%s/%.40s", s_dir, de->d_name);
        zb_device_t *d = load_file(p);
        if (!d) {
            bad++;
            ZB_LOGW(TAG, "skip unreadable %s", de->d_name);
            continue;
        }
        if (s_n >= ZB_DEVDB_CAP || zb_dev_find(d->ieee)) { // known devices stay even above a lowered limit
            zb_dev_free_eps(d);
            if (d->options)
                cJSON_Delete(d->options);
            zb_free(d);
            continue;
        }
        d->active = false; // until heard from
        s_dev[s_n++] = d;
    }
    closedir(dir);
    ZB_LOGI(TAG, "loaded %u devices (%d unreadable)", s_n, bad);
    return s_n;
}
