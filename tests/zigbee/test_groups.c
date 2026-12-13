// Host unit tests: Zigbee groups = homed groupRequest / restoreGroups / groupAction + the group as a device
// (exposes = intersection of the members, MQTT state/set/avail, HA + HOMEd discovery). The core/adapter calls are
// stubbed and the ZCL request is answered by the test like a real device would. Build: make -C tests/zigbee test
// (test_groups --dump prints the golden strings).
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "zb_zclf.h"
#include "zb_groups.h"
#include "zb_core_int.h"
#include "zb_disc.h"
#include "disc_homed.h"
#include "zb_mqtt.h"
#include "zb_handlers.h"
#include "zb_port.h"
#include "zb_power.h"
void zb_port_set_root(const char *r); // port_posix.c

static int fails, checks, dump;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
#define HEX(...) ((const uint8_t[]){__VA_ARGS__})

// ---- goldens (output of the code, reviewed; --dump prints them) ----
static const char *G_EXPOSES, *G_CLUSTERS, *G_GROUP, *G_STATE_A, *G_MQTT_A, *G_MQTT_B, *G_STATE_B, *G_DEVFILE, *G_HA0, *G_HA1, *G_HOMED, *G_MCL;
#include "test_groups_golden.h"

// ---- Groups cluster codec (core/zclf.c), golden bytes ----
static void test_codec(void)
{
    uint8_t b[16];
    // homed: zclHeader(FC_CLUSTER_SPECIFIC, tsn, 0x00) + groupId LE + empty name
    size_t n = zcl_build_group(b, sizeof(b), 0x2A, ZCL_GROUP_ADD, 0x1234);
    CHECK(n == 6 && !memcmp(b, HEX(0x01, 0x2A, 0x00, 0x34, 0x12, 0x00), 6));
    n = zcl_build_group(b, sizeof(b), 3, ZCL_GROUP_REMOVE, 1);
    CHECK(n == 5 && !memcmp(b, HEX(0x01, 0x03, 0x03, 0x01, 0x00), 5));
    n = zcl_build_group(b, sizeof(b), 3, ZCL_GROUP_REMOVE_ALL, 0);
    CHECK(n == 3 && !memcmp(b, HEX(0x01, 0x03, 0x04), 3));
    n = zcl_build_group(b, sizeof(b), 3, ZCL_GROUP_VIEW, 7);
    CHECK(n == 5 && !memcmp(b, HEX(0x01, 0x03, 0x01, 0x07, 0x00), 5));
    n = zcl_build_group(b, sizeof(b), 3, ZCL_GROUP_GET_MEMBERSHIP, 7);
    CHECK(n == 6 && !memcmp(b, HEX(0x01, 0x03, 0x02, 0x01, 0x07, 0x00), 6));
    CHECK(zcl_build_group(b, 2, 3, ZCL_GROUP_ADD, 7) == 0);
    zcl_hdr_t h;
    zcl_group_rsp_t r;
    CHECK(zcl_parse_group_rsp(HEX(0x09, 0x2A, 0x00, 0x00, 0x34, 0x12), 6, &h, &r) && r.cmd == ZCL_GROUP_ADD && !r.status && r.group == 0x1234);
    CHECK(zcl_parse_group_rsp(HEX(0x09, 0x2A, 0x00, 0x8A, 0x34, 0x12), 6, &h, &r) && r.status == ZCL_GROUP_STATUS_DUPLICATE);
    CHECK(zcl_parse_group_rsp(HEX(0x09, 1, 0x00, 0x89, 1, 0), 6, &h, &r) && r.status == ZCL_GROUP_STATUS_NO_SPACE && r.group == 1);
    CHECK(zcl_parse_group_rsp(HEX(0x09, 1, 0x01, 0x00, 0x05, 0x00, 3, 'A', 'B', 'C'), 10, &h, &r) && r.cmd == ZCL_GROUP_VIEW && r.group == 5 && r.name_len == 3 && !memcmp(r.name, "ABC", 3));
    CHECK(zcl_parse_group_rsp(HEX(0x09, 1, 0x02, 0xFE, 2, 0x05, 0x00, 0x34, 0x12), 9, &h, &r) && r.capacity == 0xFE && r.n_list == 2 && r.list[3] == 0x12);
    CHECK(zcl_parse_group_rsp(HEX(0x09, 1, 0x03, 0x8B, 0x05, 0x00), 6, &h, &r) && r.cmd == ZCL_GROUP_REMOVE && r.status == ZCL_GROUP_STATUS_NOT_FOUND);
    CHECK(!zcl_parse_group_rsp(HEX(0x09, 1, 0x01, 0x00, 0x05, 0x00, 9, 'A'), 8, &h, &r));
    CHECK(!zcl_parse_group_rsp(HEX(0x08, 1, 0x0A, 0, 1, 0x10, 1), 7, &h, &r));
}

// ---- stubs of the core (zb_core.c / zb_glue.c): the "core task" = the API thread + the tick thread ----
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t s_tsn = 0x0F;
static uint8_t s_zcl[64], s_mcl[64], s_ep;
static size_t s_zlen, s_mlen;
static uint16_t s_cluster, s_mcluster, s_mgroup;
static zb_device_t *s_d;
static int s_uni, s_mcast;
static char s_last_event[24];
static uint64_t s_set_ieee;
static int s_set_ep;
static char s_set_json[96];

uint8_t zb_core_tsn(void) { return ++s_tsn; }
void zb_core_lock(void) { pthread_mutex_lock(&s_lock); }
void zb_core_unlock(void) { pthread_mutex_unlock(&s_lock); }
esp_err_t zb_core_save(const zb_device_t *d) { return zb_devdb_save(d); }
esp_err_t zb_core_send_zcl(const zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len)
{
    s_d = (zb_device_t *)d;
    s_ep = ep;
    s_cluster = cluster;
    memcpy(s_zcl, zcl, len > sizeof(s_zcl) ? sizeof(s_zcl) : len);
    s_zlen = len;
    s_uni++;
    return ESP_OK;
}
esp_err_t zb_core_send_group(uint16_t group, uint8_t src_ep, uint16_t cluster, const uint8_t *zcl, uint16_t len)
{
    (void)src_ep;
    s_mgroup = group;
    s_mcluster = cluster;
    memcpy(s_mcl, zcl, len > sizeof(s_mcl) ? sizeof(s_mcl) : len);
    s_mlen = len;
    s_mcast++;
    return ESP_OK;
}
void zb_core_notify(const zb_device_t *d, const char *event) { (void)d; snprintf(s_last_event, sizeof(s_last_event), "%s", event); }
esp_err_t zb_cmd_post(zb_cmd_t cmd, uint64_t ieee, uint16_t arg, const void *data, uint16_t len)
{
    if (cmd == ZB_CMD_SET) { // MQTT -> core (as on_cmd() does for a group)
        s_set_ieee = ieee;
        s_set_ep = arg;
        snprintf(s_set_json, sizeof(s_set_json), "%.*s", len, (const char *)data);
        return ESP_OK;
    }
    cJSON *j = cJSON_Parse((const char *)data); // ZB_CMD_GLUE: run in the core task right away
    if (!j) return ESP_ERR_INVALID_ARG;
    zb_group_cmd_core(j);
    cJSON_Delete(j);
    return ESP_OK;
}

// ---- MQTT transport of the test ----
static char s_topic[96], s_payload[160];
static int s_pub;
static uint32_t s_now = 100000;
static int t_pub(const char *topic, const char *data, int len, int qos, int retain)
{
    (void)len; (void)qos; (void)retain;
    snprintf(s_topic, sizeof(s_topic), "%s", topic);
    snprintf(s_payload, sizeof(s_payload), "%s", data);
    return s_pub++;
}
static const char *t_base(void) { return "XZG-test"; }
static uint32_t t_now(void) { return s_now; }
static const zb_mqtt_io_t s_io = {.pub = t_pub, .base = t_base, .now_ms = t_now};
static int t_set(uint64_t ieee, uint8_t ep, const char *values_json) // = m_set() of the glue: post to the core
{
    return zb_cmd_post(ZB_CMD_SET, ieee, ep, values_json, (uint16_t)strlen(values_json)) == ESP_OK ? 0 : -1;
}
static const zb_mqtt_core_t s_core = {.find = zb_dev_find, .set = t_set};

static int t_tx(const zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len) // = tx() of the glue
{
    if (zb_is_group(d->ieee)) return zb_core_send_group(zb_group_of(d->ieee), 1, cluster, zcl, len) == ESP_OK ? 0 : -1;
    return zb_core_send_zcl(d, ep, cluster, zcl, len) == ESP_OK ? 0 : -1;
}

// = zb_glue_group_set() of the glue (not linked here): the action frame comes from the group device
int zb_glue_group_set(uint16_t id, const cJSON *values)
{
    const zb_device_t *g = zb_group_dev(zb_group_ieee(id));
    return g && cJSON_IsObject(values) ? zb_handlers_set((zb_device_t *)g, 0, values, NULL) : -1;
}

static zb_device_t *add_dev(uint64_t ieee, const uint16_t *in, uint8_t n)
{
    zb_device_t *d = zb_devdb_add(ieee, 0x1000 + (uint16_t)ieee);
    zb_dev_set_ep(d, 1, 0x0104, 0x0100, in, n, NULL, 0);
    d->logical_type = 1;
    d->power_source = ZB_PS_MAINS;
    d->interview = ZB_IV_DONE;
    d->lib_state = ZB_LIB_GENERIC;
    d->active = d->rx_on_idle = true;
    snprintf(d->name, sizeof(d->name), "dev%02llx", (unsigned long long)ieee);
    return d;
}

// the device answers the last Groups cluster request (same TSN) with this ZCL frame
static void answer(const uint8_t *p, size_t n)
{
    uint8_t buf[64];
    buf[0] = p[0];
    buf[1] = s_zcl[1];
    memcpy(buf + 2, p + 2, n - 2);
    zb_evt_t e = {.src_ep = s_ep, .nwk = s_d->nwk, .cluster = ZCL_CLUSTER_GROUPS, .profile = 0x0104, .len = (uint16_t)n, .data = buf};
    zb_core_lock();
    zb_group_on_zcl(s_d, &e);
    zb_core_unlock();
}

static char *json(cJSON *j)
{
    char *s = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    return s;
}

typedef struct { const char *txt; cJSON *out; esp_err_t e; } arg_t;
static void *api_thread(void *p)
{
    arg_t *x = p;
    cJSON *c = cJSON_Parse(x->txt);
    x->e = zb_group_api(c, &x->out);
    cJSON_Delete(c);
    return NULL;
}
// command of a REST client (own thread, waits for the device); the device answers with ans (NULL = never)
static cJSON *gcmd(const char *txt, const uint8_t *ans, size_t n)
{
    pthread_t th;
    arg_t x = {txt, NULL, 0};
    int before = s_uni;
    pthread_create(&th, NULL, api_thread, &x);
    if (ans) { // wait for the request of the device, then answer it
        for (int i = 0; s_uni == before && i < 2000; i++) usleep(1000);
        CHECK(s_uni == before + 1);
        answer(ans, n);
    }
    pthread_join(th, NULL);
    if (x.e != ESP_OK)
        printf("  (api %s -> %s)\n", txt, esp_err_to_name(x.e));
    return x.out;
}
static void *tick_thread(void *p)
{
    (void)p;
    for (int i = 0; i < 6000; i++) {
        zb_core_lock();
        zb_group_tick(zb_ms());
        zb_core_unlock();
        usleep(2000);
    }
    return NULL;
}
static void expect_frame(const uint8_t *exp, size_t n)
{
    CHECK(s_zlen == n && s_zcl[0] == exp[0] && !memcmp(s_zcl + 2, exp + 2, n - 2) && s_zcl[1] == s_tsn && s_ep == 1 && s_cluster == 4);
}
// got is malloc'd (or NULL); --dump prints it, otherwise it must equal want
static void golden(const char *name, char *got, const char *want)
{
    if (dump)
        printf("GOLD %s %s\n", name, got ? got : "(null)");
    else if (!got || strcmp(got, want)) {
        fails++;
        printf("FAIL golden %s:\n  got  %s\n  want %s\n", name, got ? got : "(null)", want);
    }
    checks++;
    free(got);
}
// file content with the non-deterministic "joined" timestamp zeroed
static char *file(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    char b[2048];
    size_t n = fread(b, 1, sizeof(b) - 1, f);
    fclose(f);
    b[n] = 0;
    char *j = strstr(b, "\"joined\":");
    if (j)
        for (j += 9; *j >= '0' && *j <= '9'; j++) *j = '0';
    return strdup(b);
}
static char *hexs(const uint8_t *p, size_t n)
{
    char *s = malloc(2 * n + 1);
    for (size_t i = 0; i < n; i++) snprintf(s + 2 * i, 3, "%02x", p[i]);
    return s;
}
static cJSON *in_json(const zb_endpoint_t *e)
{
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; i < e->n_in; i++) cJSON_AddItemToArray(a, cJSON_CreateNumber(e->in[i]));
    return a;
}
typedef struct { char *list[8]; int n; char comp[16], obj[48]; } ha_t;
static void ha_cb(const zb_device_t *d, const zb_expose_t *x, void *arg)
{
    ha_t *h = arg;
    zb_ha_ctx_t c = {"XZG-test", "homeassistant", "XZG-80"};
    for (int i = 0; h->n < 8; i++) {
        char comp[16], obj[48];
        char *j = zb_ha_build(&c, d, x, i, comp, obj);
        if (!j) break;
        asprintf(&h->list[h->n], "%s/%s/group_1/%s/config %s", c.prefix, comp, obj, j);
        h->n++;
        free(j);
    }
}

int main(int argc, char **argv)
{
    dump = argc > 1 && !strcmp(argv[1], "--dump");
    test_codec();
    goldens();
    char root[64], pf[96], pd[96];
    snprintf(root, sizeof(root), "/tmp/zbtestgroups-%d", (int)getpid());
    snprintf(pf, sizeof(pf), "%s/groups.json", root);
    snprintf(pd, sizeof(pd), "%s/dev/00124b0000000002.json", root);
    char rm[96];
    snprintf(rm, sizeof(rm), "rm -rf %s", root);
    if (system(rm)) return 2;
    zb_port_set_root(root);
    zb_mqtt_set_io(&s_io);
    zb_mqtt_set_core(&s_core);
    zb_handlers_set_tx(t_tx);

    static const uint16_t in_a[] = {4, 6, 8, 0x0702}, in_b[] = {4, 6, 8};
    uint64_t ia = 0x00124b0000000001ULL, ib = 0x00124b0000000002ULL;
    zb_devdb_init(root, 150);
    zb_device_t *a = add_dev(ia, in_a, 4), *b = add_dev(ib, in_b, 3);
    a->lqi = 80;
    b->lqi = 60;
    zb_groups_init();
    pthread_t tt;
    pthread_create(&tt, NULL, tick_thread, NULL);

    // ---- definition + membership requests (homed ZigBee::groupRequest) ----
    cJSON *r = gcmd("{\"action\":\"create\",\"id\":1,\"name\":\"Kitchen\"}", NULL, 0);
    CHECK(r && cJSON_IsTrue(cJSON_GetObjectItem(r, "ok")));
    cJSON_Delete(r);
    golden("groups.json", file(pf), "{\"groups\":[{\"id\":1,\"name\":\"Kitchen\"}]}");
    CHECK(zb_group_count() == 1 && !strcmp(zb_group_at(0)->name, "Kitchen") && zb_group_at(0)->nwk == 1);
    r = gcmd("{\"action\":\"create\",\"id\":0,\"name\":\"bad\"}", NULL, 0);
    CHECK(r && cJSON_IsFalse(cJSON_GetObjectItem(r, "ok"))); // id 0 is the broadcast...
    cJSON_Delete(r);

    s_uni = 0;
    r = gcmd("{\"action\":\"member\",\"id\":1,\"ieee\":\"00124b0000000001\",\"cmd\":\"add\"}", HEX(0x09, 0x00, 0x00, 0x00, 0x01, 0x00), 6);
    expect_frame(HEX(0x01, 0x11, 0x00, 0x01, 0x00, 0x00), 6); // Add Group 1, empty name
    CHECK(r && cJSON_IsTrue(cJSON_GetObjectItem(r, "ok")) && cJSON_GetObjectItem(r, "status")->valueint == 0 && s_uni == 1);
    cJSON_Delete(r);
    CHECK(!strcmp(s_last_event, "groupRequest") && a->ep[0].n_grp == 1 && a->ep[0].grp[0] == 1);
    r = gcmd("{\"action\":\"member\",\"id\":1,\"ieee\":\"00124b0000000001\",\"cmd\":\"add\"}", HEX(0x09, 0x00, 0x00, 0x8A, 0x01, 0x00), 6);
    CHECK(r && cJSON_IsTrue(cJSON_GetObjectItem(r, "ok")) && cJSON_GetObjectItem(r, "status")->valueint == 0x8A && a->ep[0].n_grp == 1); // duplicate = there
    cJSON_Delete(r);
    r = gcmd("{\"action\":\"member\",\"id\":1,\"ieee\":\"00124b0000000002\",\"cmd\":\"add\"}", HEX(0x09, 0x00, 0x00, 0x00, 0x01, 0x00), 6);
    CHECK(r && cJSON_IsTrue(cJSON_GetObjectItem(r, "ok")) && b->ep[0].n_grp == 1);
    cJSON_Delete(r);
    r = gcmd("{\"action\":\"member\",\"id\":1,\"ieee\":\"00124b00000000ff\",\"cmd\":\"add\"}", NULL, 0);
    CHECK(r && cJSON_IsFalse(cJSON_GetObjectItem(r, "ok")) && !strcmp(cJSON_GetObjectItem(r, "error")->valuestring, "notFound"));
    cJSON_Delete(r);

    // ---- the group as a device: exposes = what both members expose ----
    const zb_device_t *g = zb_group_at(0);
    char ids[ZB_GROUP_ID_STR_MAX];
    CHECK(g && zb_is_group(g->ieee) && !strcmp(zb_group_id_str(g->ieee, ids), "group_1") && !strcmp(zb_group_id_str(ia, ids), "00124b0000000001"));
    CHECK(g->desc && g->n_ep == 1 && g->ep[0].ep == 1);
    golden("exposes", json(zb_expose_json(g)), G_EXPOSES);
    golden("in-clusters", json(in_json(&g->ep[0])), G_CLUSTERS);
    golden("group.json", json(zb_group_json(1)), G_GROUP);
    cJSON *gj = zb_groups_json();
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(gj, "groups")) == 1);
    cJSON_Delete(gj);

    // ---- state = last report of a member; availability = any member online ----
    a->state = cJSON_Parse("{\"status\":\"on\",\"level\":100,\"power\":12.5}");
    b->state = cJSON_Parse("{\"status\":\"off\"}");
    usleep(50000); // tick (20 ms here): linkQuality of the group = the weakest online member (b)
    CHECK(g->lqi == 60);
    s_pub = 0;
    s_now += 300; // MQTT: one publish per device and 200 ms, the postponed one goes out on tick
    zb_core_lock();
    zb_group_on_state(a);
    zb_core_unlock();
    zb_mqtt_tick();
    golden("state A", json(cJSON_Duplicate(g->state, 1)), G_STATE_A);
    golden("mqtt state A", strdup(s_payload), G_MQTT_A);
    CHECK(!strcmp(s_topic, "XZG-test/zigbee/group_1/state") && s_pub == 1);
    s_now += 300;
    zb_core_lock();
    zb_group_on_state(b);
    zb_core_unlock();
    zb_mqtt_tick();
    golden("mqtt state B", strdup(s_payload), G_MQTT_B);
    golden("group state B", json(cJSON_Duplicate(g->state, 1)), G_STATE_B);
    b->offline = a->offline = true;
    usleep(30000);
    golden("avail", strdup(s_payload), "offline");
    CHECK(!strcmp(s_topic, "XZG-test/zigbee/group_1/avail") && g->offline);
    a->offline = b->offline = false;

    // ---- MQTT set topic of a group + one multicast frame per key (homed groupAction) ----
#define ON_DATA(t, p) zb_mqtt_on_data(t, (int)strlen(t), p, (int)strlen(p))
    CHECK(ON_DATA("XZG-test/zigbee/group_1/set", "{\"status\":\"toggle\"}") && s_set_ieee == zb_group_ieee(1) && s_set_ep == 0);
    CHECK(!strcmp(s_set_json, "{\"status\":\"toggle\"}"));
    CHECK(ON_DATA("XZG-test/zigbee/group_1/set/level", "200") && !strcmp(s_set_json, "{\"level\":200}"));
    CHECK(!ON_DATA("XZG-test/zigbee/group_x/set", "x") && !ON_DATA("XZG-test/zigbee/group_0/set", "x") && !ON_DATA("XZG-test/zigbee/group_1/avail", "x"));
    CHECK(ON_DATA("XZG-test/zigbee/00124b0000000001/set", "{\"status\":\"on\"}") && s_set_ieee == ia); // devices as before
    CHECK(!ON_DATA("XZG-test/zigbee/group_1/state", "x") && s_set_ieee == ia); // echo of our own state is ignored
    s_mcast = 0;
    r = gcmd("{\"action\":\"set\",\"id\":1,\"values\":{\"status\":\"toggle\",\"level\":200}}", NULL, 0); // one frame per key
    CHECK(r && cJSON_IsTrue(cJSON_GetObjectItem(r, "ok")) && s_mcast == 2);
    cJSON_Delete(r);
    golden("multicast frame", hexs(s_mcl, s_mlen), G_MCL);
    CHECK(s_mgroup == 1 && s_mcluster == 8); // (handlers number their own TSNs, as for devices)
    r = gcmd("{\"action\":\"set\",\"id\":1,\"values\":{\"power\":1}}", NULL, 0);
    CHECK(r && cJSON_IsFalse(cJSON_GetObjectItem(r, "ok")) && s_mcast == 2); // power is reported, it is no action
    cJSON_Delete(r);

    // ---- View / Get Group Membership / Remove / Remove All ----
    r = gcmd("{\"action\":\"member\",\"id\":1,\"ieee\":\"00124b0000000002\",\"cmd\":\"view\"}", HEX(0x09, 0x00, 0x01, 0x00, 0x01, 0x00, 0x03, 0x4B, 0x69, 0x74), 10);
    expect_frame(HEX(0x01, 0x11, 0x01, 0x01, 0x00), 5);
    CHECK(r && cJSON_IsTrue(cJSON_GetObjectItem(r, "ok")));
    cJSON_Delete(r);
    r = gcmd("{\"action\":\"member\",\"id\":1,\"ieee\":\"00124b0000000002\",\"cmd\":\"membership\"}", HEX(0x09, 0x00, 0x02, 0x08, 0x02, 0x01, 0x00, 0x07, 0x00), 9);
    expect_frame(HEX(0x01, 0x11, 0x02, 0x01, 0x01, 0x00), 6);
    CHECK(r && cJSON_IsTrue(cJSON_GetObjectItem(r, "ok")) && b->ep[0].n_grp == 2 && b->ep[0].grp[1] == 7); // the list follows the device
    cJSON_Delete(r);
    golden("device file", file(pd), G_DEVFILE);
    r = gcmd("{\"action\":\"member\",\"id\":1,\"ieee\":\"00124b0000000001\",\"cmd\":\"remove\"}", HEX(0x09, 0x00, 0x03, 0x00, 0x01, 0x00), 6);
    expect_frame(HEX(0x01, 0x11, 0x03, 0x01, 0x00), 5);
    CHECK(r && cJSON_IsTrue(cJSON_GetObjectItem(r, "ok")) && a->ep[0].n_grp == 0);
    cJSON_Delete(r);
    r = gcmd("{\"action\":\"member\",\"id\":1,\"ieee\":\"00124b0000000002\",\"cmd\":\"removeAll\"}", HEX(0x08, 0x00, 0x0B, 0x04, 0x00), 5); // default response (global command) to Remove All Groups
    expect_frame(HEX(0x01, 0x11, 0x04), 3);
    CHECK(r && cJSON_IsTrue(cJSON_GetObjectItem(r, "ok")) && b->ep[0].n_grp == 0 && ((const zb_desc_t *)g->desc)->n_exp == 0); // no members, no exposes
    cJSON_Delete(r);

    // ---- no answer: homed retries (2) then fails; inactive devices are refused ----
    s_uni = 0;
    r = gcmd("{\"action\":\"member\",\"id\":1,\"ieee\":\"00124b0000000001\",\"cmd\":\"add\"}", NULL, 0);
    CHECK(r && cJSON_IsFalse(cJSON_GetObjectItem(r, "ok")) && !strcmp(cJSON_GetObjectItem(r, "error")->valuestring, "failed") && s_uni == 3);
    cJSON_Delete(r);
    CHECK(!zb_group_last(NULL, NULL, NULL));
    a->active = false;
    r = gcmd("{\"action\":\"member\",\"id\":1,\"ieee\":\"00124b0000000001\",\"cmd\":\"add\"}", NULL, 0);
    CHECK(r && !strcmp(cJSON_GetObjectItem(r, "error")->valuestring, "inactive"));
    cJSON_Delete(r);
    a->active = true;
    r = gcmd("{\"action\":\"member\",\"id\":9,\"ieee\":\"00124b0000000001\",\"cmd\":\"add\"}", NULL, 0);
    CHECK(r && !strcmp(cJSON_GetObjectItem(r, "error")->valuestring, "notFound"));
    cJSON_Delete(r);

    // ---- restoreGroups (homed): the groups of a device again, one after the other ----
    r = gcmd("{\"action\":\"create\",\"id\":7,\"name\":\"Hall\"}", NULL, 0);
    cJSON_Delete(r);
    r = gcmd("{\"action\":\"member\",\"id\":1,\"ieee\":\"00124b0000000002\",\"cmd\":\"add\"}", HEX(0x09, 0x00, 0x00, 0x00, 0x01, 0x00), 6);
    cJSON_Delete(r);
    r = gcmd("{\"action\":\"member\",\"id\":7,\"ieee\":\"00124b0000000002\",\"cmd\":\"add\"}", HEX(0x09, 0x00, 0x00, 0x00, 0x07, 0x00), 6);
    cJSON_Delete(r);
    CHECK(b->ep[0].n_grp == 2);
    s_uni = 0;
    r = gcmd("{\"action\":\"restore\",\"ieee\":\"00124b0000000002\"}", NULL, 0);
    CHECK(r && cJSON_IsTrue(cJSON_GetObjectItem(r, "ok")));
    cJSON_Delete(r);
    for (int i = 0; i < 2; i++) { // 10 s later (test: 40 ms): Add Group 1, then Add Group 7
        for (int k = 0; s_uni != i + 1 && k < 2000; k++) usleep(1000);
        expect_frame(HEX(0x01, 0x11, 0x00, i ? 0x07 : 0x01, 0x00, 0x00), 6);
        answer(HEX(0x09, 0x00, 0x00, 0x00, i ? 0x07 : 0x01, 0x00), 6);
    }
    CHECK(s_uni == 2);
    r = gcmd("{\"action\":\"member\",\"id\":1,\"ieee\":\"00124b0000000001\",\"cmd\":\"add\"}", HEX(0x09, 0x00, 0x00, 0x00, 0x01, 0x00), 6);
    cJSON_Delete(r); // two members again for the discovery goldens

    // ---- discovery of the group (the unchanged HA + HOMEd builders) ----
    ha_t h = {.n = 0};
    zb_expose_list(g, ha_cb, &h);
    CHECK(h.n >= 1 && h.n <= 8);
    for (int i = 0; i < h.n; i++) golden("ha", h.list[i], i == 0 ? G_HA0 : i == 1 ? G_HA1 : "");
    golden("homed", json(zb_homed_definition(g, "XZG-test")), G_HOMED);
    char hid[24];
    zb_homed_id(g->ieee, hid);
    golden("homed id", strdup(hid), "zb_group_1");

    // ---- after a reboot: groups.json + "g" of the endpoints ----
    a->state = b->state = NULL; // not owned any more (old table)
    zb_devdb_init(root, 150);
    CHECK(zb_devdb_load() == 2);
    b = zb_dev_find(ib);
    CHECK(b && b->ep[0].n_grp == 2 && b->ep[0].grp[0] == 1 && b->ep[0].grp[1] == 7);
    golden("groups.json 2", file(pf), "{\"groups\":[{\"id\":1,\"name\":\"Kitchen\"},{\"id\":7,\"name\":\"Hall\"}]}");

    // ---- delete: membership records + file + retained topics cleared ----
    r = gcmd("{\"action\":\"delete\",\"id\":1}", NULL, 0);
    CHECK(r && cJSON_IsTrue(cJSON_GetObjectItem(r, "ok")) && b->ep[0].n_grp == 1 && b->ep[0].grp[0] == 7);
    cJSON_Delete(r);
    golden("groups.json after delete", file(pf), "{\"groups\":[{\"id\":7,\"name\":\"Hall\"}]}");
    CHECK(!strcmp(s_topic, "XZG-test/zigbee/group_1/avail") && s_payload[0] == 0 && zb_group_count() == 1 && !zb_group_json(1));
    r = gcmd("{\"action\":\"delete\",\"id\":1}", NULL, 0);
    CHECK(r && !strcmp(cJSON_GetObjectItem(r, "error")->valuestring, "notFound"));
    cJSON_Delete(r);
    if (system(rm)) return 2;
    printf("test_groups: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
