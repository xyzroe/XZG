// automation_glue.c - automations task, queue, hooks, port vtable, safe mode, rules file (A3). Contract: automation_glue.h,
// xzg_automation_component/SCHEMA.md C3-C5, plan §6-§8. Pure safety logic: automation_safe.h.
#include "sdkconfig.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "nvs.h"
#include "cJSON.h"
#include "automation_glue.h"
#include "automation_hooks.h"
#include "automation_api.h"
#include "automation_safe.h"
#include "settings.h"
#include "config.h"
#include "events.h"
#include "mqtt.h"
#include "ota.h"
#include "uarts.h"
#include "timesync.h"
#include "eth.h"
#include "per.h"
#include "chip.h"
#include "temp1w.h"
extern ThisConfigStruct hwConfig;
extern SysVarsStruct vars;
#include "zb_ctl.h"
#include "radio_info.h"
#include "radio_events.h"
#include "ldr_proto.h"
#include "utils/fs.h"
#include "xzg_parts.h"
#if CONFIG_XZG_ZIGBEE
#include "xzg_zigbee.h"
#include "zb_types.h"
#include "zb_core.h"
#include "zigbee_glue.h"
#endif
#if CONFIG_XZG_BLE_PARSE
#include "xzg_ble.h"
#include "ble_props.h"
#include "ble_glue.h"
#endif
#if CONFIG_XZG_IR
#include "xzg_ir.h"
#endif

static const char *TAG = "automation";
static const char s_empty[] = "{\"v\":1,\"rules\":[]}";

#define AU_START_DELAY_MS ((automationCfg.delay ? automationCfg.delay : 60u) * 1000u) // automationCfg.delay, s
#define AU_WAIT_MAX_MS    200u      // queue wait cap: control requests and the 1 s housekeeping stay responsive
#define AU_CTL_WAIT_MS    500u
#define AU_STACK          4096
#define AU_PRIO           3
#define AU_DEVS_MAX       32
#define AU_MQF_MAX        16
#define AU_NVS_KEY        "automationCrash"
#define AU_LOG_SMALL      1024
#define AU_LOG_BIG        4096

/* ---------------------------------------------------------------- state */

static QueueHandle_t s_q;                 // events (never deleted once created: producers may hold the handle)
static QueueHandle_t s_ctl;               // control requests (pointer to ctl_t)
static SemaphoreHandle_t s_ctl_mtx;       // one control request at a time
static SemaphoreHandle_t s_file_mtx;      // rules file
static SemaphoreHandle_t s_mq_mtx;        // mqtt filter copy
static TaskHandle_t s_task;
static volatile bool s_run;               // task alive and engine loaded
static volatile uint32_t s_drops;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static esp_timer_handle_t s_start_t, s_clear_t, s_restart_t;
static bool s_inited;

// producer filters, copied at swap time (SCHEMA C3)
static volatile uint32_t s_mask;
static uint64_t s_devs[AU_DEVS_MAX];
static int s_ndevs = -1;                  // -1 = filter off
typedef struct { char *topic; char *key; } mqf_t;
static mqf_t s_mqf[AU_MQF_MAX];
static const char *s_mq_topics[AU_MQF_MAX];
static int s_nmqf;
static char *s_mq_pool;                   // one block holding all filter strings
static au_echo_t s_mq_echo;             // own publishes (topic hash), under s_mux

// auto task only
static au_echo_t s_zb_echo;
static uint32_t s_radio_last[2];
static au_port_t s_port;

// crash / safe mode
RTC_NOINIT_ATTR static uint32_t s_rtc_mark;
RTC_NOINIT_ATTR static uint32_t s_rtc_restart_epoch;
RTC_NOINIT_ATTR static uint32_t s_rtc_restart_chk;
static au_crash_t s_crash;

// log ring
static char *s_log;
static size_t s_log_sz, s_log_head, s_log_len;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
static bool paused(void) { return uarts_flash_mode() || ota_writing(); }

/* ---------------------------------------------------------------- crash NVS */

static uint32_t crash_load(void)
{
    nvs_handle_t h;
    uint32_t v = 0;
    if (nvs_open(LDR_NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, AU_NVS_KEY, &v);
        nvs_close(h);
    }
    return v;
}

static void crash_store(uint32_t v)
{
    nvs_handle_t h;
    if (nvs_open(LDR_NS, NVS_READWRITE, &h) != ESP_OK) return;
    if (v) nvs_set_u32(h, AU_NVS_KEY, v);
    else nvs_erase_key(h, AU_NVS_KEY);
    nvs_commit(h);
    nvs_close(h);
}

/* ---------------------------------------------------------------- rules file */

static void fs_lock(void) { if (s_file_mtx) xSemaphoreTake(s_file_mtx, portMAX_DELAY); }
static void fs_unlock(void) { if (s_file_mtx) xSemaphoreGive(s_file_mtx); }

static int file_read(const char *path, char **buf, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0 || sz > 65536) { fclose(f); return -1; }
    char *b = malloc((size_t)sz + 1);
    if (!b) { fclose(f); return -2; }
    size_t r = fread(b, 1, (size_t)sz, f);
    fclose(f);
    b[r] = 0;
    *buf = b;
    *n = r;
    return 0;
}

int au_rules_read(char **buf, size_t *n)
{
    fs_lock();
    int r = file_read(AU_RULES_PATH, buf, n);
    if (r == -1 && file_read(AU_RULES_PATH ".bak", buf, n) == 0) {   // lost between the two renames of a save: the previous file
        ESP_LOGW(TAG, "rules file missing, using %s.bak", AU_RULES_PATH);
        rename(AU_RULES_PATH ".bak", AU_RULES_PATH);
        r = 0;
    }
    fs_unlock();
    if (r == 0) return 0;
    *buf = strdup(s_empty);
    *n = *buf ? strlen(*buf) : 0;
    return *buf ? 0 : -1;
}

static int rules_write_locked(const char *json, size_t n)
{
    if (persist_state() != PERSIST_OK) return -AU_E_PERSIST;
    mkdir(AU_RULES_DIR, 0775);   // the rules file lives in its own directory
    static const char tmp[] = AU_RULES_PATH ".tmp", bak[] = AU_RULES_PATH ".bak";
    FILE *f = fopen(tmp, "wb");
    if (!f) return -AU_E_PERSIST;
    bool ok = fwrite(json, 1, n, f) == n;
    ok = fflush(f) == 0 && ok;
    ok = fsync(fileno(f)) == 0 && ok;
    ok = fclose(f) == 0 && ok;
    if (!ok) { unlink(tmp); return -AU_E_PERSIST; }
    struct stat st;
    if (stat(AU_RULES_PATH, &st) == 0) {
        unlink(bak);
        if (rename(AU_RULES_PATH, bak) != 0) { unlink(tmp); return -AU_E_PERSIST; }
    }
    if (rename(tmp, AU_RULES_PATH) != 0) {
        rename(bak, AU_RULES_PATH);   // put the old one back
        return -AU_E_PERSIST;
    }
    if (stat(AU_RULES_PATH, &st) != 0 || (size_t)st.st_size != n) {   // read-back: the size, no second buffer
        ESP_LOGE(TAG, "rules file: written %u, stored %ld", (unsigned)n, (long)st.st_size);
        return -AU_E_PERSIST;
    }
    return 0;
}

int au_rules_write(const char *json, size_t n)
{
    fs_lock();
    int r = rules_write_locked(json, n);
    fs_unlock();
    if (r) ESP_LOGE(TAG, "rules write failed (%d)", errno);
    return r;
}

// Sets "on" of rule id in the file. 0 ok, -1 no such rule, <0 other errors.
static int rules_set_on(uint8_t id, bool on)
{
    fs_lock();
    char *b = NULL;
    size_t n = 0;
    int r = -1;
    if (file_read(AU_RULES_PATH, &b, &n) == 0) {
        cJSON *root = cJSON_ParseWithLength(b, n);
        cJSON *rules = cJSON_GetObjectItem(root, "rules"), *it;
        cJSON_ArrayForEach(it, rules) {
            if (cJSON_GetNumberValue(cJSON_GetObjectItem(it, "id")) != id) continue;
            cJSON_DeleteItemFromObject(it, "on");
            cJSON_AddBoolToObject(it, "on", on);
            char *s = cJSON_PrintUnformatted(root);
            r = s ? rules_write_locked(s, strlen(s)) : -AU_E_NOMEM;
            free(s);
            break;
        }
        cJSON_Delete(root);
        free(b);
    }
    fs_unlock();
    return r;
}

/* ---------------------------------------------------------------- limits / blocks */

static bool has_psram(void) { return heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0; }

void au_glue_limits(au_limits_t *l)
{
    static const au_limits_t small = AU_LIMITS_SMALL, big = AU_LIMITS_BIG;
    *l = has_psram() ? big : small;
}

static bool zb_active(void)
{
#if CONFIG_XZG_ZIGBEE
    return zigbee_glue_line() != ZB_LINE_OFF;
#else
    return false;
#endif
}

uint32_t au_glue_blocks(void)
{
    uint32_t b = AU_BLK_RADIO | AU_BLK_MQTT | AU_BLK_SYS;
#if CONFIG_XZG_ZIGBEE
    b |= AU_BLK_ZB;   // compiled in; zbActive in the status tells whether the coordinator runs
#endif
#if CONFIG_XZG_BLE_PARSE
    b |= AU_BLK_BLE;
#endif
#if CONFIG_XZG_IR
    b |= AU_BLK_IR;
#endif
    return b;
}

/* ---------------------------------------------------------------- log ring */

static void log_add(const char *line)
{
    if (!s_log) return;
    size_t n = strlen(line);
    taskENTER_CRITICAL(&s_mux);
    for (size_t i = 0; i <= n; i++) {   // incl. the '\n' replacing NUL
        s_log[(s_log_head + s_log_len) % s_log_sz] = i < n ? line[i] : '\n';
        if (s_log_len < s_log_sz) s_log_len++;
        else s_log_head = (s_log_head + 1) % s_log_sz;
    }
    taskEXIT_CRITICAL(&s_mux);
}

char *au_glue_log_text(void)
{
    char *o = malloc(s_log_sz + 1);
    if (!o) return NULL;
    size_t k = 0;
    if (s_log) {
        taskENTER_CRITICAL(&s_mux);
        size_t i = 0;
        if (s_log_len == s_log_sz)   // skip the partial first line
            while (i < s_log_len && s_log[(s_log_head + i) % s_log_sz] != '\n') i++, (void)0;
        if (i < s_log_len && s_log_len == s_log_sz) i++;
        for (; i < s_log_len; i++) o[k++] = s_log[(s_log_head + i) % s_log_sz];
        taskEXIT_CRITICAL(&s_mux);
    }
    o[k] = 0;
    return o;
}

static uint32_t stamp(void)
{
    if (timesync_valid()) return (uint32_t)time(NULL);
    return now_ms() / 1000;
}

static void glog(uint8_t rule, const char *text)
{
    char line[144];
    snprintf(line, sizeof line, "%lu r%u %s", (unsigned long)stamp(), rule, text);
    ESP_LOGI(TAG, "%s", line);
    log_add(line);
    char js[176];
    cJSON *s = cJSON_CreateString(line);   // SSE data as one JSON string (no newlines)
    if (s && cJSON_PrintPreallocated(s, js, sizeof js, false)) events_send("automation_log", js);
    cJSON_Delete(s);
}

/* ---------------------------------------------------------------- port vtable (auto task only) */

static bool p_wall(struct tm *lt, uint32_t *epoch)
{
    if (!timesync_valid()) return false;
    time_t t = time(NULL);
    if (lt) localtime_r(&t, lt);
    if (epoch) *epoch = (uint32_t)t;
    return true;
}

#if CONFIG_XZG_ZIGBEE
static bool p_zb_get(uint64_t ieee, const char *key, char *out, size_t n, uint32_t *age_s)
{
    if (!zb_active()) return false;
    if (key && !key[0]) {   // "" = availability (automation_port.h): age 0 when online, UINT32_MAX when offline
        bool ok = false;
        zb_core_lock();
        const zb_device_t *d = zb_dev_find(ieee);
        if (d && !d->removed) {
            ok = true;
            if (out && n) snprintf(out, n, "%s", d->offline ? "false" : "true");
            if (age_s) *age_s = d->offline ? UINT32_MAX : 0;
        }
        zb_core_unlock();
        return ok;
    }
    return xzg_zigbee_get(ieee, key, out, n, age_s);
}
static int p_zb_set(uint64_t ieee, uint8_t ep, const char *json)
{
    if (paused() || !zb_active()) return -1;
    if (xzg_zigbee_set(ieee, ep, json) != ESP_OK) return -1;
    cJSON *o = cJSON_Parse(json), *it;   // remember every key we set: their reports come back as ORIGIN_AUTO
    const uint32_t t = now_ms();
    cJSON_ArrayForEach(it, o) if (it->string) au_echo_add(&s_zb_echo, ieee, au_hash(it->string), t);
    cJSON_Delete(o);
    return 0;
}
static uint64_t p_zb_group(uint16_t g) { return g ? zb_group_ieee(g) : 0; }
#endif

#if CONFIG_XZG_BLE_PARSE
static float dec_div(uint8_t dec)   // 10^dec without libm pow
{
    float d = 1;
    while (dec--) d *= 10;
    return d;
}
static bool p_ble_get(uint64_t mac, uint8_t prop, uint8_t inst, float *val, uint32_t *age_s)
{
    if (bleCfg.bleRole != BLE_ROLE_PARSE) return false;
    uint8_t m[6];
    for (int i = 0; i < 6; i++) m[i] = (uint8_t)(mac >> (8 * (5 - i)));
    int32_t raw;
    if (!xzg_ble_get(m, prop, inst, &raw, age_s)) return false;
    const ble_prop_info_t *pi = ble_prop(prop);
    *val = (float)raw / dec_div(pi ? pi->dec : 0);
    return true;
}
static int p_ble_cmd(const char *name, const char *json, int len)
{
    if (paused() || bleCfg.bleRole != BLE_ROLE_PARSE) return -1;
    ble_reply_t rep;   // the BLE command layer needs a reply (NULL = ESP_ERR_INVALID_ARG); waits for the result
    const esp_err_t r = xzg_ble_command(name, json, len, &rep);
    const bool ok = r == ESP_OK && !rep.reason;
    if (r == ESP_OK) {
        if (rep.reason) ESP_LOGW(TAG, "ble %s: %s", name, rep.reason);
        xzg_ble_reply_free(&rep);
    }
    return ok ? 0 : -1;
}
#endif

#if CONFIG_XZG_IR
static uint8_t s_cur;               // rule whose actions run now (p_running), for IR failure lines
static volatile uint8_t s_ir_rule;  // last rule that queued IR codes and when: a later send error event is its failure
static volatile uint32_t s_ir_ms;

// IR command with a reply: a refused command (unknown device, unlearned key, value the model does not have, busy, blocked,
// no transmitter) is a failed action: rule result err:refused and a log line with the IR reason. Codes are sent later by
// the IR task; a "sendFailed"/"blocked" error event from it is logged for this rule by au_glue_ir_event().
static int p_ir_cmd(const char *name, const char *json, int len)
{
    if (paused() || !name) return -1;
    char *b = NULL;
    if (!json) {   // preset by name: IR lib command "run" {"name":".."} (IR_INTERFACES.md "For the application")
        cJSON *o = cJSON_CreateObject();
        b = o && cJSON_AddStringToObject(o, "name", name) ? cJSON_PrintUnformatted(o) : NULL;
        cJSON_Delete(o);
        if (!b) return -1;
        json = b;
        len = (int)strlen(b);
    }
    ir_reply_t rep;
    const char *cmd = b ? "run" : name;
    const esp_err_t r = xzg_ir_command(cmd, json, len, &rep);
    const char *why = r != ESP_OK ? esp_err_to_name(r) : rep.reason;
    char line[96];
    if (why) {
        snprintf(line, sizeof line, "ir %s%s: %s", b ? "preset " : name, b ? name : "", why);
        glog(s_cur, line);
    } else {
        s_ir_rule = s_cur;
        s_ir_ms = (uint32_t)(esp_timer_get_time() / 1000);
    }
    if (r == ESP_OK) xzg_ir_reply_free(&rep);
    cJSON_free(b);
    return why ? -1 : 0;
}

// assumed state of IR virtual device `dev` (last command sent), one field as a JSON literal
static bool p_ir_get(uint16_t dev, const char *key, char *out, size_t n)
{
    char q[8];
    ir_reply_t rep;
    snprintf(q, sizeof q, "%u", (unsigned)dev);   // "device" takes the bare id (as GET /api/ir/device?id=), not {"id":N}
    if (xzg_ir_command("device", q, (int)strlen(q), &rep) != ESP_OK) return false;
    cJSON *o = !rep.reason && rep.json ? cJSON_Parse(rep.json) : NULL;
    xzg_ir_reply_free(&rep);
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(o, "state"), *v = cJSON_GetObjectItemCaseSensitive(st, key);
    const cJSON *mode = cJSON_GetObjectItemCaseSensitive(st, "mode");
    bool ok = true;
    if (!v && !strcmp(key, "on") && cJSON_IsString(mode)) snprintf(out, n, "%s", strcmp(mode->valuestring, "off") ? "true" : "false");
    else if (cJSON_IsString(v)) snprintf(out, n, "\"%s\"", v->valuestring);
    else if (cJSON_IsNumber(v)) snprintf(out, n, "%g", v->valuedouble);
    else if (cJSON_IsBool(v)) snprintf(out, n, "%s", cJSON_IsTrue(v) ? "true" : "false");
    else ok = false;
    cJSON_Delete(o);
    return ok;
}

// IR task: an error event of a queued send within 5 s of an automation IR action fails that action (logged for the rule)
void au_glue_ir_event(const char *event, const char *json)
{
    if (!s_run || !event || !json || strcmp(event, "ir_event") || !strstr(json, "\"event\":\"error\"")) return;
    if (!strstr(json, "\"cmd\":\"send\"") || !s_ir_rule) return;
    if ((uint32_t)(esp_timer_get_time() / 1000) - s_ir_ms > 5000) return;
    char why[24] = "", line[64];
    const char *p = strstr(json, "\"reason\":\"");
    if (p) sscanf(p + 10, "%23[^\"]", why);
    snprintf(line, sizeof line, "ir send failed: %s", why[0] ? why : "error");
    glog(s_ir_rule, line);
    s_ir_rule = 0;
}
#endif

static int p_mqtt_pub(const char *topic, const char *payload, int qos, bool retain)
{
    if (paused()) return -1;
    const uint32_t h = au_hash(topic) | (uint32_t)strlen(topic) << 16;
    taskENTER_CRITICAL(&s_mux);
    au_echo_add(&s_mq_echo, 0, h, now_ms());
    taskEXIT_CRITICAL(&s_mux);
    return mqtt_au_publish(topic, payload, qos, retain) >= 0 ? 0 : -1;
}
static bool p_mqtt_up(void) { return mqtt_au_connected(); }
static const char *p_mqtt_base(void) { return mqtt_base_topic(); }

static int p_radio_reset(int uart)
{
    if (paused() || uart < 1 || uart > 2) return -1;
    const int idx = uart - 1;
    if (!zb_ctl_can_reset(idx) || zb_ctl_is_busy(idx)) return -1;
    if (!au_limit_ok(now_ms(), &s_radio_last[idx], AU_RADIO_RESET_MS)) return -1;
    if (!zb_ctl_run_async(idx, ZB_SEQ_RESET)) return -1;
    radio_info_invalidate(idx, true);   // as the manual reset (api.c): read the radio again -> "radio" trigger `info`
    return 0;
}

static uint32_t rtc_restart_chk(uint32_t e) { return e ^ 0x5EEDA770u; }

static void do_restart(void *arg) { (void)arg; esp_restart(); }

static int p_restart(void)
{
    if (paused()) return -1;
    uint32_t last = s_rtc_restart_chk == rtc_restart_chk(s_rtc_restart_epoch) ? s_rtc_restart_epoch : 0;
    uint32_t epoch = 0;
    p_wall(NULL, &epoch);
    if (!au_restart_ok(now_ms() / 1000, epoch, &last)) return -1;
    s_rtc_restart_epoch = last;
    s_rtc_restart_chk = rtc_restart_chk(last);
    if (!s_restart_t) {
        const esp_timer_create_args_t a = {.callback = do_restart, .name = "au_rst"};
        if (esp_timer_create(&a, &s_restart_t) != ESP_OK) return -1;
    }
    glog(0, "restart in 3 s");
    return esp_timer_start_once(s_restart_t, 3000000ULL) == ESP_OK ? 0 : -1;
}

static void p_state(uint8_t rule, const char *res, uint8_t tt, uint8_t tc)
{
    char js[96];
    int k = snprintf(js, sizeof js, "{\"id\":%u,\"res\":\"%.40s\"", rule, res ? res : "");
    if (tt != AU_TRACE_NONE) k += snprintf(js + k, sizeof js - k, ",\"tt\":%u", tt);
    if (tc != AU_TRACE_NONE) k += snprintf(js + k, sizeof js - k, ",\"tc\":%u", tc);
    snprintf(js + k, sizeof js - k, "}");
    events_send("automation_state", js);
}

// gateway device (gw): board temperature (+ tempOffset), 1-Wire temperature, link states as "1"/"0"
static bool netif_has_ip(esp_netif_t *n);
static bool gw_temp(int src, float *c)
{
    if (src == 1) return temp1w_get(c);
    if (!chip_temperature(c)) return false;
    *c += (int8_t)hwConfig.tempOffset;
    return true;
}

static bool p_gw_get(const char *key, char *out, size_t n)
{
    float c;
    int v;
    if (!strcmp(key, "temp") || !strcmp(key, "temp2")) {
        if (!gw_temp(key[4] == '2', &c)) return false;
        snprintf(out, n, "%.1f", (double)c);
        return true;
    }
    if (!strcmp(key, "eth")) v = netif_has_ip(eth_get_netif());
    else if (!strcmp(key, "wlan")) v = netif_has_ip(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"));
    else if (!strcmp(key, "ap")) v = vars.apStarted;
    else if (!strcmp(key, "mqtt")) v = mqtt_au_connected();
    else if (!strcmp(key, "vpn")) v = vars.vpnWgConnect || vars.vpnHnInit;
    else return false;
    snprintf(out, n, "%d", v);
    return true;
}

static void p_save_enabled(uint8_t rule, bool on)
{
    if (rules_set_on(rule, on) != 0) ESP_LOGW(TAG, "rule %u: on=%d not saved", rule, on);
}

static void p_running(uint8_t rule)
{
    s_rtc_mark = au_rtc_mark(rule);
#if CONFIG_XZG_IR
    if (rule) s_cur = rule;
#endif
}

static void port_fill(void)
{
    memset(&s_port, 0, sizeof s_port);
    s_port.now_ms = now_ms;
    s_port.wall = p_wall;
#if CONFIG_XZG_ZIGBEE
    s_port.zb_get = p_zb_get;
    s_port.zb_set = p_zb_set;
    s_port.zb_group = p_zb_group;
#endif
#if CONFIG_XZG_BLE_PARSE
    s_port.ble_get = p_ble_get;
    s_port.ble_cmd = p_ble_cmd;
#endif
#if CONFIG_XZG_IR
    s_port.ir_cmd = p_ir_cmd;
    s_port.ir_get = p_ir_get;
#endif
    s_port.mqtt_pub = p_mqtt_pub;
    s_port.mqtt_up = p_mqtt_up;
    s_port.mqtt_base = p_mqtt_base;
    s_port.radio_reset = p_radio_reset;
    s_port.restart = p_restart;
    s_port.log = glog;
    s_port.state = p_state;
    s_port.gw_get = p_gw_get;
    s_port.save_enabled = p_save_enabled;
    s_port.running = p_running;
    s_port.lat = automationCfg.lat;
    s_port.lon = automationCfg.lon;
}

/* ---------------------------------------------------------------- producer filters */

typedef struct {
    uint32_t mask;
    int ndevs;
    uint64_t devs[AU_DEVS_MAX];
    int nmqf;
    mqf_t mqf[AU_MQF_MAX];
    char *pool;
} filt_t;

// From a set we still own (before the swap). Strings are copied: the set is freed by the auto task later.
static bool filt_build(const au_set_t *s, filt_t *f)
{
    memset(f, 0, sizeof *f);
    f->mask = au_subs(s);
    int n = au_devs(s, f->devs, AU_DEVS_MAX);
    f->ndevs = n > AU_DEVS_MAX ? -1 : n;
    au_mqtt_filter_t mf[AU_MQF_MAX];
    int m = au_mqtt_filters(s, mf, AU_MQF_MAX);
    if (m > AU_MQF_MAX) {
        ESP_LOGW(TAG, "%d mqtt filters, only %d used", m, AU_MQF_MAX);
        m = AU_MQF_MAX;
    }
    size_t len = 0;
    for (int i = 0; i < m; i++) len += strlen(mf[i].topic) + 1 + (mf[i].key ? strlen(mf[i].key) + 1 : 0);
    if (m) {
        if (!(f->pool = malloc(len))) return false;
        char *p = f->pool;
        for (int i = 0; i < m; i++) {
            f->mqf[i].topic = strcpy(p, mf[i].topic);
            p += strlen(p) + 1;
            if (mf[i].key) { f->mqf[i].key = strcpy(p, mf[i].key); p += strlen(p) + 1; }
        }
    }
    f->nmqf = m;
    return true;
}

static void filt_install(filt_t *f)
{
    taskENTER_CRITICAL(&s_mux);
    s_mask = 0;   // nothing passes while the tables change
    memcpy(s_devs, f->devs, sizeof s_devs);
    s_ndevs = f->ndevs;
    taskEXIT_CRITICAL(&s_mux);
    xSemaphoreTake(s_mq_mtx, portMAX_DELAY);
    char *old = s_mq_pool;
    memcpy(s_mqf, f->mqf, sizeof s_mqf);
    s_nmqf = f->nmqf;
    for (int i = 0; i < AU_MQF_MAX; i++) s_mq_topics[i] = s_mqf[i].topic;
    s_mq_pool = f->pool;
    f->pool = NULL;
    xSemaphoreGive(s_mq_mtx);
    free(old);
    s_mask = f->mask;
}

static void filt_clear(void)
{
    filt_t f;
    memset(&f, 0, sizeof f);
    f.ndevs = 0;
    filt_install(&f);
}

/* ---------------------------------------------------------------- producers */

static bool dev_filtered(const au_event_t *e)
{
    if (e->src == AU_SRC_BLE) return true;
    return e->src == AU_SRC_ZB && e->kind != AU_K_NET;
}

void au_post(const au_event_t *e)
{
    if (!s_q || !s_run || !e) return;
    if (!(s_mask & (1u << e->kind))) return;
    if (paused()) { s_drops++; return; }
    if (dev_filtered(e)) {
        bool ok;
        taskENTER_CRITICAL(&s_mux);
        ok = au_dev_in(s_devs, s_ndevs, e->dev);
        taskEXIT_CRITICAL(&s_mux);
        if (!ok) return;
    }
    au_event_t r = *e;
    if (!r.t) r.t = now_ms();
    if (!r.key_h && r.key[0]) r.key_h = au_hash(r.key);
    if (xQueueSend(s_q, &r, 0) != pdTRUE) s_drops++;
}

static void cpy(char *dst, size_t n, const char *src)
{
    if (!src) { dst[0] = 0; return; }
    strncpy(dst, src, n - 1);
    dst[n - 1] = 0;
}

void au_post_sys(uint8_t kind, const char *val)
{
    if (!s_run || !(s_mask & (1u << kind))) return;
    au_event_t e = {.src = AU_SRC_SYS, .kind = kind};
    cpy(e.val, sizeof e.val, val);
    au_post(&e);
}

char *au_glue_mqtt_topics(int *count)
{
    *count = 0;
    if (!s_mq_mtx) return NULL;
    xSemaphoreTake(s_mq_mtx, portMAX_DELAY);
    size_t len = 1;
    for (int i = 0; i < s_nmqf; i++) len += strlen(s_mq_topics[i]) + 1;
    char *b = s_nmqf ? malloc(len) : NULL, *p = b;
    for (int i = 0; b && i < s_nmqf; i++) p = stpcpy(p, s_mq_topics[i]) + 1;
    if (b) { *p = 0; *count = s_nmqf; }
    xSemaphoreGive(s_mq_mtx);
    return b;
}

void au_glue_mqtt_rx(const char *topic, int tlen, const char *data, int dlen)
{
    if (!s_run || !(s_mask & (1u << AU_K_MQTT_MSG)) || !topic || tlen <= 0 || tlen > 255) return;
    char t[256];
    memcpy(t, topic, (size_t)tlen);
    t[tlen] = 0;
    const uint32_t h = au_hash(t) | (uint32_t)tlen << 16;
    bool own;
    taskENTER_CRITICAL(&s_mux);
    own = au_echo_hit(&s_mq_echo, 0, h, now_ms(), AU_ECHO_MQ_MS);
    taskEXIT_CRITICAL(&s_mux);
    if (own) return;
    au_event_t e = {.src = AU_SRC_MQTT, .kind = AU_K_MQTT_MSG};
    cpy(e.key, sizeof e.key, tlen >= (int)sizeof e.key ? t + tlen - (sizeof e.key - 1) : t);
    xSemaphoreTake(s_mq_mtx, portMAX_DELAY);
    for (int i = 0; i < s_nmqf; i++) {
        if (!au_topic_match(s_mqf[i].topic, t)) continue;
        e.ep = (uint8_t)i;
        if (s_mqf[i].key) {
            if (!data || !au_json_field(data, (size_t)dlen, s_mqf[i].key, e.val, sizeof e.val)) continue;
        } else {
            au_raw_val(e.val, sizeof e.val, data, data ? dlen : 0);   // "ON" -> "\"ON\"": compares like a JSON string
        }
        e.key_h = 0;
        e.t = 0;
        au_post(&e);
    }
    xSemaphoreGive(s_mq_mtx);
}

// ---- hooks (foreign tasks: copy and post, never block). Prototypes: automation_hooks.h.

#if CONFIG_XZG_ZIGBEE
void au_glue_zb_change(const zb_change_t *c)
{
    static const uint8_t map[] = {[ZB_CH_VALUE] = AU_K_VALUE, [ZB_CH_ACTION] = AU_K_ACTION, [ZB_CH_JOINED] = AU_K_JOINED,
                                  [ZB_CH_LEFT] = AU_K_LEFT, [ZB_CH_ONLINE] = AU_K_ONLINE, [ZB_CH_OFFLINE] = AU_K_OFFLINE,
                                  [ZB_CH_NETWORK] = AU_K_NET};
    if (!s_run || (unsigned)c->kind >= sizeof map || !map[c->kind]) return;
    const uint8_t k = map[c->kind];
    if (!(s_mask & (1u << k))) return;
    au_event_t e = {.src = AU_SRC_ZB, .kind = k, .ep = c->ep, .dev = c->ieee};
    if (k == AU_K_VALUE || k == AU_K_ACTION) {
        cpy(e.key, sizeof e.key, c->key ? c->key : k == AU_K_ACTION ? "action" : "");
        cpy(e.val, sizeof e.val, c->val);
        cpy(e.old, sizeof e.old, c->old);
    }
    au_post(&e);
}
#endif

#if CONFIG_XZG_BLE_PARSE
// last value per (device, value) for {{old}} and `cross` (the BLE component reports only the new value); events are not kept
#define AU_BLE_OLD_N 24
static struct { uint64_t dev; uint8_t prop, inst; char v[sizeof(((au_event_t *)0)->old)]; } s_ble_old[AU_BLE_OLD_N];
static uint8_t s_ble_old_next;

void au_glue_ble_change(const ble_change_t *c)
{
    if (!s_run || !(s_mask & (1u << AU_K_VALUE)) || !c->mac) return;
    au_event_t e = {.src = AU_SRC_BLE, .kind = AU_K_VALUE, .prop = c->prop, .inst = c->inst};
    for (int i = 0; i < 6; i++) e.dev = e.dev << 8 | c->mac[i];
    const ble_prop_info_t *pi = ble_prop(c->prop);
    const uint8_t kind = pi ? pi->kind : BLE_K_NUM;
    // JSON literals like the Zigbee values: an event is its word ("press"), on/off is true/false (the editor offers these)
    if (c->text) snprintf(e.val, sizeof e.val, "\"%.29s\"", c->text);
    else if (kind == BLE_K_EVENT) { const char *w = ble_event_name(c->raw); snprintf(e.val, sizeof e.val, "\"%.29s\"", w ? w : ""); }
    else if (kind == BLE_K_BIN) cpy(e.val, sizeof e.val, c->raw ? "true" : "false");
    else snprintf(e.val, sizeof e.val, "%g", (double)((float)c->raw / dec_div(pi ? pi->dec : 0)));
    if (pi && pi->name) cpy(e.key, sizeof e.key, pi->name);
    if (kind != BLE_K_EVENT) {   // called from the one BLE worker task only: no lock needed
        int f = -1;
        for (int i = 0; i < AU_BLE_OLD_N && f < 0; i++)
            if (s_ble_old[i].dev == e.dev && s_ble_old[i].prop == c->prop && s_ble_old[i].inst == c->inst) f = i;
        if (f < 0) { f = s_ble_old_next; s_ble_old_next = (uint8_t)((s_ble_old_next + 1) % AU_BLE_OLD_N); s_ble_old[f].v[0] = 0; }
        else cpy(e.old, sizeof e.old, s_ble_old[f].v);
        s_ble_old[f].dev = e.dev; s_ble_old[f].prop = c->prop; s_ble_old[f].inst = c->inst;
        cpy(s_ble_old[f].v, sizeof s_ble_old[f].v, e.val);
    }
    au_post(&e);
}
#endif

#if CONFIG_XZG_IR
static void unquote(char *s)
{
    size_t n = strlen(s);
    if (n >= 2 && s[0] == '"' && s[n - 1] == '"') { memmove(s, s + 1, n - 2); s[n - 2] = 0; }
}
void au_glue_ir_received(const char *json, size_t n)
{
    if (!s_run || !(s_mask & (1u << AU_K_IR)) || !json) return;
    au_event_t e = {.src = AU_SRC_IR, .kind = AU_K_IR};
    if (au_json_field(json, n, "name", e.key, sizeof e.key)) unquote(e.key);
    if (au_json_field(json, n, "protocol", e.old, sizeof e.old)) unquote(e.old);
    char d[32];
    if (au_json_field(json, n, "data", d, sizeof d)) {      // byte protocols: "0x" + data hex
        unquote(d);
        snprintf(e.val, sizeof e.val, "0x%.29s", d);
    } else if (au_json_field(json, n, "command", d, sizeof d)) {  // address/command protocols: 0x<addr16><cmd16>
        unsigned long cmd = strtoul(d, NULL, 10), addr = 0;
        if (au_json_field(json, n, "address", d, sizeof d)) addr = strtoul(d, NULL, 10);
        snprintf(e.val, sizeof e.val, "0x%lX", addr << 16 | (cmd & 0xffff));
    }
    au_post(&e);
}
#endif

static void radio_cb(int uart, const char *event, const char *json)
{
    (void)json;
    if (!s_run || uart < 1 || uart > 2 || !event) return;
    au_event_t e = {.src = AU_SRC_RADIO, .kind = strcmp(event, "fw") ? AU_K_RADIO_INFO : AU_K_RADIO_FW, .ep = (uint8_t)uart};
    au_post(&e);
}

/* ---------------------------------------------------------------- control requests */

enum { CTL_SWAP = 1, CTL_RUN, CTL_ENABLE, CTL_STATUS, CTL_STOP, CTL_CHECK };
typedef struct {
    uint8_t op, id;
    bool on;
    au_set_t *set;
    filt_t *filt;
    char *out;            // CTL_STATUS / CTL_CHECK: buffer of n
    size_t n;
    volatile int res;
    volatile bool abandoned;
    SemaphoreHandle_t done;
} ctl_t;

static int ctl_send(ctl_t *c)
{
    if (!s_run || !s_ctl) return -2;
    xSemaphoreTake(s_ctl_mtx, portMAX_DELAY);
    c->done = xSemaphoreCreateBinary();
    if (!c->done) { xSemaphoreGive(s_ctl_mtx); return -2; }
    int r = -2;
    if (xQueueSend(s_ctl, &c, pdMS_TO_TICKS(100)) == pdTRUE) {
        const au_event_t wake = {0};
        xQueueSend(s_q, &wake, 0);   // src 0 = wake-up only
        if (xSemaphoreTake(c->done, pdMS_TO_TICKS(AU_CTL_WAIT_MS)) == pdTRUE) r = c->res;
        else {
            taskENTER_CRITICAL(&s_mux);
            bool late = c->res != -100;
            if (!late) c->abandoned = true;
            taskEXIT_CRITICAL(&s_mux);
            if (late) { xSemaphoreTake(c->done, portMAX_DELAY); r = c->res; }
            else { xSemaphoreGive(s_ctl_mtx); return -2; }   // the task frees c and done
        }
    }
    vSemaphoreDelete(c->done);
    xSemaphoreGive(s_ctl_mtx);
    return r;
}

static void ctl_finish(ctl_t *c, int res)
{
    taskENTER_CRITICAL(&s_mux);
    bool ab = c->abandoned;
    if (!ab) c->res = res;
    taskEXIT_CRITICAL(&s_mux);
    if (!ab) { xSemaphoreGive(c->done); return; }
    vSemaphoreDelete(c->done);
    if (c->filt) { free(c->filt->pool); free(c->filt); }
    free(c->out);
    free(c);
}

static ctl_t *ctl_new(uint8_t op)
{
    ctl_t *c = calloc(1, sizeof *c);
    if (c) { c->op = op; c->res = -100; }
    return c;
}

static void ctl_free(ctl_t *c, int r)
{
    if (r == -2 && c->abandoned) return;   // owned by the task now
    if (c->filt) { free(c->filt->pool); free(c->filt); }
    free(c->out);
    free(c);
}

/* ---------------------------------------------------------------- task */

static bool s_net_up, s_mqtt_up;
static uint32_t s_hk_ms, s_heap_ms;
static const char *const s_gw_keys[] = {"eth", "wlan", "ap", "mqtt", "vpn", "temp", "temp2"};
#define GW_N (sizeof s_gw_keys / sizeof s_gw_keys[0])
static char s_gw_val[GW_N][8];   // last posted value per key, "" = none yet / no value

static bool netif_has_ip(esp_netif_t *n)
{
    esp_netif_ip_info_t ip;
    return n && esp_netif_is_netif_up(n) && esp_netif_get_ip_info(n, &ip) == ESP_OK && ip.ip.addr;
}

static bool net_up(void)
{
    esp_netif_t *n[2] = {eth_get_netif(), esp_netif_get_handle_from_ifkey("WIFI_STA_DEF")};
    for (int i = 0; i < 2; i++) {
        esp_netif_ip_info_t ip;
        if (n[i] && esp_netif_is_netif_up(n[i]) && esp_netif_get_ip_info(n[i], &ip) == ESP_OK && ip.ip.addr) return true;
    }
    return false;
}

static void sys_event(uint8_t kind, const char *val)
{
    au_event_t e = {.src = AU_SRC_SYS, .kind = kind, .t = now_ms()};
    cpy(e.val, sizeof e.val, val);
    au_engine_event(&e);
}

// gateway properties s_gw_keys[0..n): AU_K_GW with val/old on a change (old "" the first time, no value = no event)
static void gw_poll(uint32_t now, size_t n)
{
    if (!(s_mask & (1u << AU_K_GW))) return;
    for (size_t i = 0; i < n; i++) {
        char v[8];
        if (!p_gw_get(s_gw_keys[i], v, sizeof v)) { s_gw_val[i][0] = 0; continue; }
        if (!strcmp(v, s_gw_val[i])) continue;
        au_event_t e = {.src = AU_SRC_SYS, .kind = AU_K_GW, .t = now};
        cpy(e.key, sizeof e.key, s_gw_keys[i]);
        e.key_h = au_hash(e.key);
        cpy(e.val, sizeof e.val, v);
        cpy(e.old, sizeof e.old, s_gw_val[i]);
        strcpy(s_gw_val[i], v);
        au_engine_event(&e);
    }
}

static void housekeeping(uint32_t now)
{
    if (now - s_hk_ms < 1000) return;
    s_hk_ms = now;
    bool n = net_up(), m = mqtt_au_connected();
    if (n != s_net_up) { s_net_up = n; sys_event(n ? AU_K_NET_UP : AU_K_NET_DOWN, NULL); }
    if (m != s_mqtt_up) { s_mqtt_up = m; sys_event(m ? AU_K_MQTT_UP : AU_K_MQTT_DOWN, NULL); }
    if (now - s_heap_ms >= 10000) {
        s_heap_ms = now;
        char v[16];
        snprintf(v, sizeof v, "%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        sys_event(AU_K_HEAP, v);
        gw_poll(now, GW_N);   // binaries + temperatures (posted on a change of >= 0.1 C only)
    } else {
        gw_poll(now, 5);      // binaries every 1 s
    }
}

static au_set_t *load_file_set(filt_t *f)
{
    char *b = NULL;
    size_t n = 0;
    au_err_t err = {0};
    au_limits_t l;
    au_glue_limits(&l);
    au_set_t *s = NULL;
    if (au_rules_read(&b, &n) == 0) {
        s = au_compile(b, n, &l, au_glue_blocks(), &err);
        if (!s) {
            char m[112];
            snprintf(m, sizeof m, "rules not loaded: %s %s %s", au_err_name(err.code), err.path, err.msg);
            glog(0, m);
        }
    }
    free(b);
    if (!s) s = au_compile(s_empty, sizeof s_empty - 1, &l, au_glue_blocks(), &err);
    if (s && !filt_build(s, f)) { au_free(s); s = NULL; }
    return s;
}

static void handle_ctl(ctl_t *c)
{
    int r = 0;
    switch (c->op) {
    case CTL_SWAP:
        au_engine_swap(c->set);
        c->set = NULL;
        filt_install(c->filt);
        break;
    case CTL_RUN: r = au_engine_run(c->id) ? 0 : -1; break;
    case CTL_ENABLE: r = au_engine_enable(c->id, c->on) ? 0 : -1; break;
    case CTL_STATUS: au_engine_status_json(c->out, c->n); break;
    case CTL_CHECK: r = au_engine_check(c->id, c->out, c->n); break;
    default: break;
    }
    ctl_finish(c, r);
}

static void tune_apply(void)
{
    const au_tune_t t = {automationCfg.rate_n, automationCfg.rate_win, automationCfg.rate_off, automationCfg.cap};
    au_engine_tune(&t);   // 0 = default, values clamped by the engine
}

static void au_task(void *arg)
{
    (void)arg;
    port_fill();
    au_engine_init(&s_port);
    tune_apply();
    filt_t *f = calloc(1, sizeof *f);
    au_set_t *s = f ? load_file_set(f) : NULL;
    if (!s) {
        ESP_LOGE(TAG, "no memory for the rule set");
        free(f);
        s_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    au_engine_swap(s);
    filt_install(f);
    free(f);
    s_net_up = net_up();
    memset(s_gw_val, 0, sizeof s_gw_val);
    s_mqtt_up = mqtt_au_connected();
    s_hk_ms = s_heap_ms = now_ms();
    s_run = true;
    mqtt_au_resubscribe();
    mqtt_au_state();
    glog(0, "engine started");
    sys_event(AU_K_BOOT, NULL);
    uint32_t next = now_ms();
    au_event_t ev;
    for (;;) {
        uint32_t now = now_ms();
        int32_t wait = (int32_t)(next - now);
        if (wait < 0) wait = 0;
        if (wait > (int32_t)AU_WAIT_MAX_MS) wait = AU_WAIT_MAX_MS;
        bool got = xQueueReceive(s_q, &ev, pdMS_TO_TICKS(wait)) == pdTRUE;
        ctl_t *c;
        bool stop = false;
        while (xQueueReceive(s_ctl, &c, 0) == pdTRUE) {
            if (c->op == CTL_STOP) { stop = true; ctl_finish(c, 0); }
            else handle_ctl(c);
        }
        if (stop) break;
        now = now_ms();
        const bool pz = paused();
        if (got && ev.src && !pz) {
            if (ev.src == AU_SRC_ZB && ev.kind == AU_K_VALUE && au_echo_hit(&s_zb_echo, ev.dev, ev.key_h, now, AU_ECHO_ZB_MS))
                ev.flags |= AU_F_ORIGIN_AUTO;
            au_engine_event(&ev);
        }
        if (pz) { next = now + 1000; continue; }   // flash mode / OTA: no timers, no actions
        housekeeping(now);
        if ((int32_t)(now - next) >= 0) next = now + au_engine_tick(now);
    }
    s_run = false;
    filt_clear();
    au_err_t err;
    au_limits_t l;
    au_glue_limits(&l);
    au_set_t *e = au_compile(s_empty, sizeof s_empty - 1, &l, au_glue_blocks(), &err);
    if (e) au_engine_swap(e);   // frees the loaded set and its run state
    s_rtc_mark = 0;
    xQueueReset(s_q);
    glog(0, "engine stopped");
    mqtt_au_state();
    s_task = NULL;
    vTaskDelete(NULL);
}

static void task_start(void)
{
    if (s_task || !au_should_run(automationCfg.on, automationCfg.safe, now_ms(), AU_START_DELAY_MS)) return;
    if (!s_q) s_q = xQueueCreate(au_queue_len(has_psram()), sizeof(au_event_t));
    if (!s_ctl) s_ctl = xQueueCreate(4, sizeof(ctl_t *));
    if (!s_q || !s_ctl) { ESP_LOGE(TAG, "no memory for the queue"); return; }
    if (xTaskCreate(au_task, "automation", AU_STACK, NULL, AU_PRIO, &s_task) != pdPASS) {
        s_task = NULL;
        ESP_LOGE(TAG, "no memory for the task");
    }
}

static void task_stop(void)
{
    if (!s_task) return;
    ctl_t *c = ctl_new(CTL_STOP);
    if (!c) return;
    int r = ctl_send(c);
    ctl_free(c, r);
    for (int i = 0; i < 50 && s_task; i++) vTaskDelay(pdMS_TO_TICKS(10));
}

/* ---------------------------------------------------------------- start / safe mode */

static void start_cb(void *arg) { (void)arg; task_start(); }

static void clear_cb(void *arg)
{
    (void)arg;
    if (!s_crash.n && !s_crash.id_n && (automationCfg.safe || !s_crash.id)) return;
    au_crash_uptime(&s_crash, automationCfg.safe);
    crash_store(au_crash_pack(s_crash));
    ESP_LOGI(TAG, "up for %d s: crash counters cleared", AU_CRASH_UP_S);
}

void au_glue_start(void)
{
#if CONFIG_XZG_AUTOMATION
    if (s_inited) return;
    s_inited = true;
    s_ctl_mtx = xSemaphoreCreateMutex();
    s_file_mtx = xSemaphoreCreateMutex();
    s_mq_mtx = xSemaphoreCreateMutex();
    s_log_sz = has_psram() ? AU_LOG_BIG : AU_LOG_SMALL;
    s_log = malloc(s_log_sz);

    const esp_reset_reason_t rr = esp_reset_reason();
    const bool crash = rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT || rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT;
    const uint8_t rtc_id = au_rtc_id(s_rtc_mark);
    s_rtc_mark = 0;
    if (rr == ESP_RST_POWERON || rr == ESP_RST_BROWNOUT) s_rtc_restart_chk = 0;
    const uint32_t old = crash_load();
    s_crash = au_crash_unpack(old);
    uint8_t dis = 0;
    const int act = au_crash_step(&s_crash, crash, rtc_id, &dis);
    if (crash) ESP_LOGW(TAG, "crash reset %u of %d (running rule %u)", s_crash.n, AU_CRASH_ENGINE_MAX, rtc_id);
    if (act & AU_SAFE_DISABLE_RULE) {
        int r = rules_set_on(dis, false);
        ESP_LOGW(TAG, "rule %u crashed %d times: disabled (%d)", dis, AU_CRASH_RULE_MAX, r);
        char m[48];
        snprintf(m, sizeof m, "disabled after %d crashes", AU_CRASH_RULE_MAX);
        glog(dis, m);
    }
    if (act & AU_SAFE_ENGINE_OFF) {
        automationCfg.safe = true;
        saveAutomationConfig(&automationCfg);
        ESP_LOGW(TAG, "%d crash resets: safe mode, suspect rule %u", AU_CRASH_ENGINE_MAX, s_crash.id);
        glog(s_crash.id, "safe mode");
    }
    if (au_crash_pack(s_crash) != old) crash_store(au_crash_pack(s_crash));

    radio_events_set_cb(radio_cb);
    const esp_timer_create_args_t ca = {.callback = clear_cb, .name = "au_clr"};
    if (esp_timer_create(&ca, &s_clear_t) == ESP_OK) esp_timer_start_once(s_clear_t, AU_CRASH_UP_S * 1000000ULL);
    const esp_timer_create_args_t sa = {.callback = start_cb, .name = "au_start"};
    if (esp_timer_create(&sa, &s_start_t) == ESP_OK) {
        uint32_t up = now_ms();
        esp_timer_start_once(s_start_t, up >= AU_START_DELAY_MS ? 1000 : (uint64_t)(AU_START_DELAY_MS - up) * 1000ULL);
    }
    ESP_LOGI(TAG, "on=%d safe=%d, start in %u s", automationCfg.on, automationCfg.safe, (unsigned)(AU_START_DELAY_MS / 1000));
#endif
}

/* ---------------------------------------------------------------- control API */

static au_set_t *compile(const char *json, size_t n, au_err_t *err)
{
    au_limits_t l;
    au_glue_limits(&l);
    memset(err, 0, sizeof *err);
    if (n > l.file) {
        err->code = AU_E_LIMIT;
        snprintf(err->msg, sizeof err->msg, "file > %u bytes", l.file);
        return NULL;
    }
    return au_compile(json, n, &l, au_glue_blocks(), err);
}

int au_glue_check(const char *json, size_t n, au_err_t *err)
{
    au_set_t *s = compile(json, n, err);
    if (!s) return err->code ? err->code : AU_E_NOMEM;
    au_free(s);
    return 0;
}

int au_glue_apply(const char *json, size_t n, bool save, au_err_t *err)
{
    au_set_t *s = compile(json, n, err);
    if (!s) return err->code ? err->code : AU_E_NOMEM;
    if (save && au_rules_write(json, n) != 0) {
        au_free(s);
        err->code = AU_E_PERSIST;
        snprintf(err->msg, sizeof err->msg, "write failed");
        return AU_E_PERSIST;
    }
    if (!s_run) { au_free(s); return 0; }   // loaded from the file at the next start
    ctl_t *c = ctl_new(CTL_SWAP);
    filt_t *f = c ? calloc(1, sizeof *f) : NULL;
    if (!f || !filt_build(s, f)) {
        au_free(s);
        free(f);
        free(c);
        err->code = AU_E_NOMEM;
        return AU_E_NOMEM;
    }
    c->set = s;
    c->filt = f;
    int r = ctl_send(c);
    if (r != 0 && !(r == -2 && c->abandoned)) au_free(c->set);   // not taken by the task
    ctl_free(c, r);
    if (r == 0) mqtt_au_resubscribe();
    return 0;   // saved; a busy task picks the file up at its next start at the latest
}

int au_glue_run(uint8_t id)
{
    if (!s_run || paused()) return -2;
    ctl_t *c = ctl_new(CTL_RUN);
    if (!c) return -2;
    c->id = id;
    int r = ctl_send(c);
    ctl_free(c, r);
    return r;
}

int au_glue_enable(uint8_t id, bool on)
{
    if (!s_run) {   // engine off: the file only
        const int r = rules_set_on(id, on);
        return r == 0 ? 0 : r == -1 ? -1 : -3;
    }
    ctl_t *c = ctl_new(CTL_ENABLE);
    if (!c) return -2;
    c->id = id;
    c->on = on;
    int r = ctl_send(c);   // the engine calls save_enabled
    ctl_free(c, r);
    return r;
}

void au_glue_latlon(float *lat, float *lon)
{
    *lat = automationCfg.lat;
    *lon = automationCfg.lon;
}

void au_glue_tune_set(int rate_n, int rate_win, int rate_off, int cap, int delay)
{
    if (rate_n >= 0) automationCfg.rate_n = (uint8_t)rate_n;
    if (rate_win >= 0) automationCfg.rate_win = (uint8_t)rate_win;
    if (rate_off >= 0) automationCfg.rate_off = (uint16_t)rate_off;
    if (cap >= 0) automationCfg.cap = (uint8_t)cap;
    if (delay >= 0) automationCfg.delay = (uint16_t)delay;
}

bool au_glue_on(void) { return automationCfg.on; }

int au_glue_cfg(bool on, float lat, float lon)
{
    if (!(lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180)) return -1;
    const bool moved = lat != automationCfg.lat || lon != automationCfg.lon;
    automationCfg.on = on;
    automationCfg.lat = lat;
    automationCfg.lon = lon;
    if (saveAutomationConfig(&automationCfg) != ESP_OK)
    {
        loadAutomationConfig(&automationCfg); // RAM follows what is stored; nothing applied
        return -2;
    }
    tune_apply();                    // live: rate limit / cap take effect at once
    if (!on || moved) task_stop();   // port lat/lon are read at task start
    if (on) task_start();
    mqtt_au_state();
    return 0;
}

int au_glue_safe_off(void)
{
    automationCfg.safe = false;
    saveAutomationConfig(&automationCfg);
    memset(&s_crash, 0, sizeof s_crash);
    crash_store(0);
    glog(0, "safe mode off");
    task_start();
    mqtt_au_state();
    return 0;
}

void au_glue_state(au_state_t *st)
{
    memset(st, 0, sizeof *st);
    st->on = automationCfg.on;
    st->safe = automationCfg.safe;
    st->running = s_run;
    st->zb_active = zb_active();
    st->suspect = automationCfg.safe || s_crash.id_n ? s_crash.id : 0;
    st->drops = s_drops + (s_run ? au_engine_drops() : 0);
}

char *au_glue_status_json(void)
{
    au_limits_t l;
    au_glue_limits(&l);
    au_state_t st;
    au_glue_state(&st);
    const size_t rn = (size_t)l.rules * 128 + 8;   // + "tt"/"tc" of the trace
    char *rules = NULL;
    if (s_run) {
        ctl_t *c = ctl_new(CTL_STATUS);
        if (c && (c->out = malloc(rn))) {
            c->out[0] = 0;
            c->n = rn;
            if (ctl_send(c) == 0) { rules = c->out; c->out = NULL; }
        }
        if (c) ctl_free(c, c->abandoned ? -2 : 0);
    }
    static const char *const names[] = {"zb", "ble", "ir", "radio", "mqtt", "sys"};
    const uint32_t b = au_glue_blocks();
    char blocks[64] = "";
    for (int i = 0, k = 0; i < 6; i++)
        if (b & (1u << i)) k += snprintf(blocks + k, sizeof blocks - k, "%s\"%s\"", k ? "," : "", names[i]);
    char *bp = NULL; // "bleProps": index = numeric prop id used by the ble trigger/condition
#if CONFIG_XZG_BLE_PARSE
    size_t bn = 4;
    for (unsigned i = 1; i < BLE_P_COUNT_; i++)
        if (ble_prop(i)) bn += strlen(ble_prop(i)->name) + 3;
    if ((bp = malloc(bn)))
    {
        size_t k = (size_t)snprintf(bp, bn, "\"\"");
        for (unsigned i = 1; i < BLE_P_COUNT_; i++)
            k += (size_t)snprintf(bp + k, bn - k, ",\"%s\"", ble_prop(i) ? ble_prop(i)->name : "");
    }
#endif
    // "gw": properties of the gateway device; temperatures only when the sensor gives a value now
    char gw[200];
    size_t g = (size_t)snprintf(gw, sizeof gw, "{\"key\":\"eth\",\"bin\":true},{\"key\":\"wlan\",\"bin\":true},"
                                                "{\"key\":\"ap\",\"bin\":true},{\"key\":\"mqtt\",\"bin\":true},"
                                                "{\"key\":\"vpn\",\"bin\":true}");
    for (int i = 0; i < 2; i++)
    {
        float c;
        if (gw_temp(i, &c))
            g += (size_t)snprintf(gw + g, sizeof gw - g, ",{\"key\":\"temp%s\",\"unit\":\"\u00b0C\",\"num\":true}", i ? "2" : "");
    }
    const size_t n = 600 + (rules ? strlen(rules) : 2) + (bp ? strlen(bp) : 0);
    char *o = malloc(n);
    if (o)
        snprintf(o, n,
                 "{\"on\":%s,\"safe\":%s,\"suspect\":%u,\"running\":%s,\"zbActive\":%s,\"lat\":%.4f,\"lon\":%.4f,"
                 "\"tune\":{\"rateN\":%u,\"rateWin\":%u,\"rateOff\":%u,\"cap\":%u,\"delay\":%u},"
                 "\"limits\":{\"rules\":%u,\"trig\":%u,\"cond\":%u,\"act\":%u,\"els\":%u,\"file\":%u,\"topic\":%u,\"payload\":%u},"
                 "\"blocks\":[%s],\"gw\":[%s],"
                 "\"bleProps\":[%s],\"drops\":%lu,\"clock\":%s,\"rules\":%s}",
                 st.on ? "true" : "false", st.safe ? "true" : "false", st.suspect, st.running ? "true" : "false",
                 st.zb_active ? "true" : "false", (double)automationCfg.lat, (double)automationCfg.lon,
                 automationCfg.rate_n, automationCfg.rate_win, automationCfg.rate_off, automationCfg.cap, automationCfg.delay, l.rules, l.trig, l.cond, l.act, l.els,
                 l.file, l.topic, l.payload, blocks, gw, bp ? bp : "", (unsigned long)st.drops, timesync_valid() ? "true" : "false",
                 rules && rules[0] ? rules : "[]");
    free(rules);
    free(bp);
    return o;
}

int au_glue_check_rule(uint8_t id, char **out)
{
    *out = NULL;
    for (size_t n = 768; n <= 3072; n *= 2) {
        ctl_t *c = ctl_new(CTL_CHECK);
        if (!c) return -3;
        if (!(c->out = malloc(n))) { free(c); return -3; }
        c->id = id;
        c->n = n;
        c->out[0] = 0;
        int r = ctl_send(c);
        const bool ab = c->abandoned;
        if (r >= 0) { *out = c->out; c->out = NULL; }
        ctl_free(c, ab ? -2 : 0);
        if (r != -2 || ab || !s_run) return r < 0 ? (r == -1 ? -1 : -2) : 0;
        // -2 = buffer too small (or a timeout): once more with a larger buffer
    }
    return -2;
}
