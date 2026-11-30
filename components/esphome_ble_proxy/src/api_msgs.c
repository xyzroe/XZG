/* ESPHome native API message layer (MIT). See api_msgs.h. */
#include "api_msgs.h"
#include <string.h>
#include "pb.h"

const char *api_msg_name(uint32_t id)
{
    switch (id) {
    case 1: return "HelloRequest"; case 2: return "HelloResponse";
    case 3: return "ConnectRequest"; case 4: return "ConnectResponse";
    case 5: return "DisconnectRequest"; case 6: return "DisconnectResponse";
    case 7: return "PingRequest"; case 8: return "PingResponse";
    case 9: return "DeviceInfoRequest"; case 10: return "DeviceInfoResponse";
    case 11: return "ListEntitiesRequest"; case 12: return "ListEntitiesBinarySensorResponse";
    case 16: return "ListEntitiesSensorResponse"; case 17: return "ListEntitiesSwitchResponse";
    case 19: return "ListEntitiesDoneResponse"; case 20: return "SubscribeStatesRequest";
    case 21: return "BinarySensorStateResponse"; case 25: return "SensorStateResponse";
    case 26: return "SwitchStateResponse"; case 28: return "SubscribeLogsRequest";
    case 33: return "SwitchCommandRequest"; case 36: return "GetTimeRequest";
    case 37: return "GetTimeResponse"; case 38: return "SubscribeHomeAssistantStatesRequest";
    case 66: return "SubscribeBluetoothLEAdvertisementsRequest";
    case 80: return "SubscribeBluetoothConnectionsFreeRequest";
    case 81: return "BluetoothConnectionsFreeResponse";
    case 93: return "BluetoothLERawAdvertisementsResponse";
    case 126: return "BluetoothScannerStateResponse"; case 127: return "BluetoothScannerSetModeRequest";
    default: return "?";
    }
}

/* ---- writer helpers (omit defaults) ---- */
static void wu(pb_writer_t *w, uint32_t f, uint64_t v) { if (v) pb_w_varint(w, f, v); }
static void wb(pb_writer_t *w, uint32_t f, bool v) { if (v) pb_w_bool(w, f, true); }
static void ws(pb_writer_t *w, uint32_t f, const char *s) { if (s[0]) pb_w_string(w, f, s); }
static void wk(pb_writer_t *w, uint32_t f, uint32_t v) { if (v) pb_w_fixed32(w, f, v); }
static int wfin(pb_writer_t *w) { return w->overflow ? -1 : (int)w->len; }

/* ---- reader helpers ---- */
static void rs(pb_reader_t *r, char *dst, size_t cap)
{
    const uint8_t *p; size_t n;
    if (!pb_r_bytes(r, &p, &n)) return;
    if (n >= cap) n = cap - 1;
    memcpy(dst, p, n); dst[n] = 0;
}
static uint32_t ru32(pb_reader_t *r) { return (uint32_t)pb_r_varint(r); }

/* Iterate fields; body must evaluate to true if it consumed the field. */
#define DEC_BEGIN(M, T) \
    memset(M, 0, sizeof(T)); \
    pb_reader_t r; pb_r_init(&r, buf, len); uint32_t f, wt; \
    while (pb_r_next(&r, &f, &wt)) { \
        if (0) {}
#define DEC_END() else pb_r_skip(&r, wt); } \
    return !r.error;
#define F_U32(n, fld) else if (f == (n) && wt == PB_VARINT) m->fld = ru32(&r);
#define F_BOOL(n, fld) else if (f == (n) && wt == PB_VARINT) m->fld = pb_r_varint(&r) != 0;
#define F_STR(n, fld) else if (f == (n) && wt == PB_LEN) rs(&r, m->fld, sizeof(m->fld));
#define F_KEY(n, fld) else if (f == (n) && wt == PB_FIXED32) m->fld = pb_r_fixed32(&r);

#define ENC_BEGIN pb_writer_t w; pb_w_init(&w, buf, cap);
#define ENC_END return wfin(&w);

/* ---- base ---- */
int api_enc_hello_req(const api_hello_req_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN ws(&w, 1, m->client_info); wu(&w, 2, m->api_version_major); wu(&w, 3, m->api_version_minor); ENC_END }
bool api_dec_hello_req(api_hello_req_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_hello_req_t) F_STR(1, client_info) F_U32(2, api_version_major) F_U32(3, api_version_minor) DEC_END() }

int api_enc_hello_resp(const api_hello_resp_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN wu(&w, 1, m->api_version_major); wu(&w, 2, m->api_version_minor); ws(&w, 3, m->server_info);
  ws(&w, 4, m->name); wu(&w, 5, m->keepalive_interval); ENC_END }
bool api_dec_hello_resp(api_hello_resp_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_hello_resp_t) F_U32(1, api_version_major) F_U32(2, api_version_minor) F_STR(3, server_info)
  F_STR(4, name) F_U32(5, keepalive_interval) DEC_END() }

int api_enc_connect_req(const api_connect_req_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN ws(&w, 1, m->password); ENC_END }
bool api_dec_connect_req(api_connect_req_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_connect_req_t) F_STR(1, password) DEC_END() }

int api_enc_connect_resp(const api_connect_resp_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN wb(&w, 1, m->invalid_password); ENC_END }
bool api_dec_connect_resp(api_connect_resp_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_connect_resp_t) F_BOOL(1, invalid_password) DEC_END() }

int api_enc_disconnect_req(const api_disconnect_req_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN wu(&w, 1, m->reason); ENC_END }
bool api_dec_disconnect_req(api_disconnect_req_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_disconnect_req_t) F_U32(1, reason) DEC_END() }

int api_enc_device_info_resp(const api_device_info_resp_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN
  wb(&w, 1, m->uses_password); ws(&w, 2, m->name); ws(&w, 3, m->mac_address); ws(&w, 4, m->esphome_version);
  ws(&w, 5, m->compilation_time); ws(&w, 6, m->model); wb(&w, 7, m->has_deep_sleep);
  ws(&w, 8, m->project_name); ws(&w, 9, m->project_version); wu(&w, 10, m->webserver_port);
  ws(&w, 12, m->manufacturer); ws(&w, 13, m->friendly_name); wu(&w, 15, m->bluetooth_proxy_feature_flags);
  ws(&w, 18, m->bluetooth_mac_address); wb(&w, 19, m->api_encryption_supported);
  ENC_END }
bool api_dec_device_info_resp(api_device_info_resp_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_device_info_resp_t)
  F_BOOL(1, uses_password) F_STR(2, name) F_STR(3, mac_address) F_STR(4, esphome_version)
  F_STR(5, compilation_time) F_STR(6, model) F_BOOL(7, has_deep_sleep) F_STR(8, project_name)
  F_STR(9, project_version) F_U32(10, webserver_port) F_STR(12, manufacturer) F_STR(13, friendly_name)
  F_U32(15, bluetooth_proxy_feature_flags) F_STR(18, bluetooth_mac_address) F_BOOL(19, api_encryption_supported)
  DEC_END() }

/* ---- entities ---- */
int api_enc_list_switch(const api_list_switch_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN ws(&w, 1, m->object_id); wk(&w, 2, m->key); ws(&w, 3, m->name); ws(&w, 5, m->icon);
  wb(&w, 6, m->assumed_state); wb(&w, 7, m->disabled_by_default); wu(&w, 8, m->entity_category);
  ws(&w, 9, m->device_class); ENC_END }
bool api_dec_list_switch(api_list_switch_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_list_switch_t) F_STR(1, object_id) F_KEY(2, key) F_STR(3, name) F_STR(5, icon)
  F_BOOL(6, assumed_state) F_BOOL(7, disabled_by_default) F_U32(8, entity_category) F_STR(9, device_class) DEC_END() }

int api_enc_list_sensor(const api_list_sensor_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN ws(&w, 1, m->object_id); wk(&w, 2, m->key); ws(&w, 3, m->name); ws(&w, 5, m->icon);
  ws(&w, 6, m->unit_of_measurement);
  if (m->accuracy_decimals) pb_w_varint(&w, 7, (uint64_t)(int64_t)m->accuracy_decimals);
  wb(&w, 8, m->force_update); ws(&w, 9, m->device_class); wu(&w, 10, m->state_class);
  wb(&w, 12, m->disabled_by_default); wu(&w, 13, m->entity_category); ENC_END }
bool api_dec_list_sensor(api_list_sensor_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_list_sensor_t) F_STR(1, object_id) F_KEY(2, key) F_STR(3, name) F_STR(5, icon)
  F_STR(6, unit_of_measurement)
  else if (f == 7 && wt == PB_VARINT) m->accuracy_decimals = (int32_t)pb_r_varint(&r);
  F_BOOL(8, force_update) F_STR(9, device_class) F_U32(10, state_class) F_BOOL(12, disabled_by_default)
  F_U32(13, entity_category) DEC_END() }

int api_enc_list_binary_sensor(const api_list_binary_sensor_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN ws(&w, 1, m->object_id); wk(&w, 2, m->key); ws(&w, 3, m->name); ws(&w, 5, m->device_class);
  wb(&w, 6, m->is_status_binary_sensor); wb(&w, 7, m->disabled_by_default); ws(&w, 8, m->icon);
  wu(&w, 9, m->entity_category); ENC_END }
bool api_dec_list_binary_sensor(api_list_binary_sensor_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_list_binary_sensor_t) F_STR(1, object_id) F_KEY(2, key) F_STR(3, name) F_STR(5, device_class)
  F_BOOL(6, is_status_binary_sensor) F_BOOL(7, disabled_by_default) F_STR(8, icon) F_U32(9, entity_category) DEC_END() }

int api_enc_switch_state(const api_switch_state_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN wk(&w, 1, m->key); wb(&w, 2, m->state); ENC_END }
bool api_dec_switch_state(api_switch_state_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_switch_state_t) F_KEY(1, key) F_BOOL(2, state) DEC_END() }

int api_enc_switch_cmd(const api_switch_cmd_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN wk(&w, 1, m->key); wb(&w, 2, m->state); ENC_END }
bool api_dec_switch_cmd(api_switch_cmd_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_switch_cmd_t) F_KEY(1, key) F_BOOL(2, state) DEC_END() }

int api_enc_sensor_state(const api_sensor_state_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN wk(&w, 1, m->key);
  { uint32_t b; memcpy(&b, &m->state, 4); if (b) pb_w_fixed32(&w, 2, b); }
  wb(&w, 3, m->missing_state); ENC_END }
bool api_dec_sensor_state(api_sensor_state_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_sensor_state_t) F_KEY(1, key)
  else if (f == 2 && wt == PB_FIXED32) { uint32_t b = pb_r_fixed32(&r); memcpy(&m->state, &b, 4); }
  F_BOOL(3, missing_state) DEC_END() }

int api_enc_binary_sensor_state(const api_binary_sensor_state_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN wk(&w, 1, m->key); wb(&w, 2, m->state); wb(&w, 3, m->missing_state); ENC_END }
bool api_dec_binary_sensor_state(api_binary_sensor_state_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_binary_sensor_state_t) F_KEY(1, key) F_BOOL(2, state) F_BOOL(3, missing_state) DEC_END() }

/* ---- misc ---- */
int api_enc_subscribe_logs_req(const api_subscribe_logs_req_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN wu(&w, 1, m->level); wb(&w, 2, m->dump_config); ENC_END }
bool api_dec_subscribe_logs_req(api_subscribe_logs_req_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_subscribe_logs_req_t) F_U32(1, level) F_BOOL(2, dump_config) DEC_END() }

int api_enc_get_time_resp(const api_get_time_resp_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN wk(&w, 1, m->epoch_seconds); ws(&w, 2, m->timezone); ENC_END }
bool api_dec_get_time_resp(api_get_time_resp_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_get_time_resp_t) F_KEY(1, epoch_seconds) F_STR(2, timezone) DEC_END() }

/* ---- BLE ---- */
int api_enc_sub_adv_req(const api_sub_adv_req_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN wu(&w, 1, m->flags); ENC_END }
bool api_dec_sub_adv_req(api_sub_adv_req_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_sub_adv_req_t) F_U32(1, flags) DEC_END() }

int api_enc_raw_advs_resp(const api_raw_advs_resp_t *m, uint8_t *buf, size_t cap)
{
    ENC_BEGIN
    for (unsigned i = 0; i < m->count && i < API_RAW_ADV_MAX; i++) {
        const api_raw_adv_t *a = &m->adv[i];
        size_t mk = pb_w_begin(&w, 1);
        pb_w_varint(&w, 1, a->address);
        pb_w_sint32(&w, 2, a->rssi);
        wu(&w, 3, a->address_type);
        if (a->data_len) pb_w_bytes(&w, 4, a->data, a->data_len > API_RAW_ADV_DATA_MAX ? API_RAW_ADV_DATA_MAX : a->data_len);
        pb_w_end(&w, mk);
    }
    ENC_END
}
static bool dec_raw_adv(api_raw_adv_t *a, const uint8_t *buf, size_t len)
{
    memset(a, 0, sizeof(*a));
    pb_reader_t r; pb_r_init(&r, buf, len); uint32_t f, wt;
    while (pb_r_next(&r, &f, &wt)) {
        if (f == 1 && wt == PB_VARINT) a->address = pb_r_varint(&r);
        else if (f == 2 && wt == PB_VARINT) { uint32_t z = ru32(&r); a->rssi = (int32_t)(z >> 1) ^ -(int32_t)(z & 1); }
        else if (f == 3 && wt == PB_VARINT) a->address_type = ru32(&r);
        else if (f == 4 && wt == PB_LEN) {
            const uint8_t *p; size_t n;
            if (pb_r_bytes(&r, &p, &n)) { if (n > API_RAW_ADV_DATA_MAX) n = API_RAW_ADV_DATA_MAX; memcpy(a->data, p, n); a->data_len = (uint8_t)n; }
        } else pb_r_skip(&r, wt);
    }
    return !r.error;
}
bool api_dec_raw_advs_resp(api_raw_advs_resp_t *m, const uint8_t *buf, size_t len)
{
    memset(m, 0, sizeof(*m));
    pb_reader_t r; pb_r_init(&r, buf, len); uint32_t f, wt;
    while (pb_r_next(&r, &f, &wt)) {
        if (f == 1 && wt == PB_LEN) {
            const uint8_t *p; size_t n;
            if (!pb_r_bytes(&r, &p, &n)) break;
            if (m->count < API_RAW_ADV_MAX) { if (!dec_raw_adv(&m->adv[m->count], p, n)) return false; m->count++; }
        } else pb_r_skip(&r, wt);
    }
    return !r.error;
}

int api_enc_scanner_set_mode_req(const api_scanner_set_mode_req_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN wu(&w, 1, m->mode); ENC_END }
bool api_dec_scanner_set_mode_req(api_scanner_set_mode_req_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_scanner_set_mode_req_t) F_U32(1, mode) DEC_END() }

int api_enc_scanner_state_resp(const api_scanner_state_resp_t *m, uint8_t *buf, size_t cap)
{ ENC_BEGIN wu(&w, 1, m->state); wu(&w, 2, m->mode); wu(&w, 3, m->configured_mode); ENC_END }
bool api_dec_scanner_state_resp(api_scanner_state_resp_t *m, const uint8_t *buf, size_t len)
{ DEC_BEGIN(m, api_scanner_state_resp_t) F_U32(1, state) F_U32(2, mode) F_U32(3, configured_mode) DEC_END() }

int api_enc_conn_free_resp(const api_conn_free_resp_t *m, uint8_t *buf, size_t cap)
{
    ENC_BEGIN
    wu(&w, 1, m->free); wu(&w, 2, m->limit);
    if (m->n_allocated) {
        size_t mk = pb_w_begin(&w, 3);
        for (unsigned i = 0; i < m->n_allocated && i < API_CONN_ALLOC_MAX; i++) {
            uint8_t t[10]; size_t n = pb_put_varint(t, sizeof t, m->allocated[i]);
            if (w.len + n > w.cap) { w.overflow = true; break; }
            memcpy(w.buf + w.len, t, n); w.len += n;
        }
        pb_w_end(&w, mk);
    }
    ENC_END
}
bool api_dec_conn_free_resp(api_conn_free_resp_t *m, const uint8_t *buf, size_t len)
{
    DEC_BEGIN(m, api_conn_free_resp_t) F_U32(1, free) F_U32(2, limit)
    else if (f == 3 && wt == PB_LEN) {
        const uint8_t *p; size_t n;
        if (!pb_r_bytes(&r, &p, &n)) break;
        while (n) {
            uint64_t v; size_t c = pb_get_varint(p, n, &v);
            if (!c) return false;
            p += c; n -= c;
            if (m->n_allocated < API_CONN_ALLOC_MAX) m->allocated[m->n_allocated++] = v;
        }
    } else if (f == 3 && wt == PB_VARINT) {
        uint64_t v = pb_r_varint(&r);
        if (m->n_allocated < API_CONN_ALLOC_MAX) m->allocated[m->n_allocated++] = v;
    }
    DEC_END()
}
