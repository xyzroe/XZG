/* ESPHome native API message layer for a BLE proxy (MIT). No malloc.
 * enc: returns encoded length, or -1 if buffer too small. Fields with default value are omitted
 *      (proto3), except the "force" fields of BluetoothLERawAdvertisement (address, rssi).
 * dec: returns true on success; strings are truncated to the buffer size (always NUL-terminated),
 *      arrays beyond their capacity are dropped, unknown fields skipped, malformed input -> false.
 * Empty messages (ids below marked "empty") have no struct: body is zero bytes. */
#ifndef API_MSGS_H
#define API_MSGS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum api_msg_id {
    API_HELLO_REQUEST = 1, API_HELLO_RESPONSE = 2,
    API_CONNECT_REQUEST = 3, API_CONNECT_RESPONSE = 4, /* AuthenticationRequest/Response */
    API_DISCONNECT_REQUEST = 5, API_DISCONNECT_RESPONSE = 6, /* response: empty */
    API_PING_REQUEST = 7, API_PING_RESPONSE = 8, /* empty */
    API_DEVICE_INFO_REQUEST = 9, API_DEVICE_INFO_RESPONSE = 10, /* request: empty */
    API_LIST_ENTITIES_REQUEST = 11, /* empty */
    API_LIST_ENTITIES_BINARY_SENSOR = 12,
    API_LIST_ENTITIES_SENSOR = 16,
    API_LIST_ENTITIES_SWITCH = 17,
    API_LIST_ENTITIES_DONE = 19, /* empty */
    API_SUBSCRIBE_STATES_REQUEST = 20, /* empty */
    API_BINARY_SENSOR_STATE = 21,
    API_SENSOR_STATE = 25,
    API_SWITCH_STATE = 26,
    API_SUBSCRIBE_LOGS_REQUEST = 28,
    API_SWITCH_COMMAND_REQUEST = 33,
    API_GET_TIME_REQUEST = 36, /* empty */
    API_GET_TIME_RESPONSE = 37,
    API_SUBSCRIBE_HA_STATES_REQUEST = 38, /* empty, ignored */
    API_SUBSCRIBE_BLE_ADVERTISEMENTS_REQUEST = 66,
    API_BLE_RAW_ADVERTISEMENTS_RESPONSE = 93,
    API_SUBSCRIBE_BLE_CONNECTIONS_FREE_REQUEST = 80, /* empty */
    API_BLE_CONNECTIONS_FREE_RESPONSE = 81,
    API_BLE_SCANNER_STATE_RESPONSE = 126,
    API_BLE_SCANNER_SET_MODE_REQUEST = 127,
};

/* "HelloRequest" etc. for logging; "?" if unknown. */
const char *api_msg_name(uint32_t id);

#define API_STR_SHORT 32
#define API_MAC_STR 18 /* "AA:BB:CC:DD:EE:FF" + NUL */
#define API_RAW_ADV_MAX 16 /* adverts per BluetoothLERawAdvertisementsResponse */
#define API_RAW_ADV_DATA_MAX 62
#define API_CONN_ALLOC_MAX 8

typedef struct { char client_info[API_STR_SHORT]; uint32_t api_version_major, api_version_minor; } api_hello_req_t;
typedef struct { uint32_t api_version_major, api_version_minor; char server_info[API_STR_SHORT]; char name[API_STR_SHORT]; uint32_t keepalive_interval; } api_hello_resp_t;
typedef struct { char password[API_STR_SHORT]; } api_connect_req_t;
typedef struct { bool invalid_password; } api_connect_resp_t;
typedef struct { uint32_t reason; } api_disconnect_req_t;

typedef struct {
    bool uses_password;
    char name[API_STR_SHORT];
    char mac_address[API_MAC_STR];
    char esphome_version[24];
    char compilation_time[32];
    char model[API_STR_SHORT];
    bool has_deep_sleep;
    char project_name[API_STR_SHORT];
    char project_version[16];
    uint32_t webserver_port;
    char manufacturer[24];
    char friendly_name[API_STR_SHORT];
    uint32_t bluetooth_proxy_feature_flags;
    char bluetooth_mac_address[API_MAC_STR];
    bool api_encryption_supported;
} api_device_info_resp_t;

typedef struct { char object_id[API_STR_SHORT]; uint32_t key; char name[API_STR_SHORT]; char icon[API_STR_SHORT];
    bool assumed_state, disabled_by_default; uint32_t entity_category; char device_class[24]; } api_list_switch_t;
typedef struct { char object_id[API_STR_SHORT]; uint32_t key; char name[API_STR_SHORT]; char icon[API_STR_SHORT];
    char unit_of_measurement[16]; int32_t accuracy_decimals; bool force_update; char device_class[24];
    uint32_t state_class; bool disabled_by_default; uint32_t entity_category; } api_list_sensor_t;
typedef struct { char object_id[API_STR_SHORT]; uint32_t key; char name[API_STR_SHORT]; char device_class[24];
    bool is_status_binary_sensor, disabled_by_default; char icon[API_STR_SHORT]; uint32_t entity_category; } api_list_binary_sensor_t;

typedef struct { uint32_t key; bool state; } api_switch_state_t;
typedef struct { uint32_t key; bool state; } api_switch_cmd_t;
typedef struct { uint32_t key; float state; bool missing_state; } api_sensor_state_t;
typedef struct { uint32_t key; bool state; bool missing_state; } api_binary_sensor_state_t;

typedef struct { uint32_t level; bool dump_config; } api_subscribe_logs_req_t;
typedef struct { uint32_t epoch_seconds; char timezone[40]; } api_get_time_resp_t;

typedef struct { uint32_t flags; } api_sub_adv_req_t;
typedef struct { uint64_t address; int32_t rssi; uint32_t address_type; uint8_t data[API_RAW_ADV_DATA_MAX]; uint8_t data_len; } api_raw_adv_t;
typedef struct { api_raw_adv_t adv[API_RAW_ADV_MAX]; uint8_t count; } api_raw_advs_resp_t;

typedef struct { uint32_t mode; } api_scanner_set_mode_req_t;
typedef struct { uint32_t state, mode, configured_mode; } api_scanner_state_resp_t;
typedef struct { uint32_t free, limit; uint64_t allocated[API_CONN_ALLOC_MAX]; uint8_t n_allocated; } api_conn_free_resp_t;

#define API_DECL(T, n) int api_enc_##n(const T *m, uint8_t *buf, size_t cap); bool api_dec_##n(T *m, const uint8_t *buf, size_t len);
API_DECL(api_hello_req_t, hello_req)
API_DECL(api_hello_resp_t, hello_resp)
API_DECL(api_connect_req_t, connect_req)
API_DECL(api_connect_resp_t, connect_resp)
API_DECL(api_disconnect_req_t, disconnect_req)
API_DECL(api_device_info_resp_t, device_info_resp)
API_DECL(api_list_switch_t, list_switch)
API_DECL(api_list_sensor_t, list_sensor)
API_DECL(api_list_binary_sensor_t, list_binary_sensor)
API_DECL(api_switch_state_t, switch_state)
API_DECL(api_switch_cmd_t, switch_cmd)
API_DECL(api_sensor_state_t, sensor_state)
API_DECL(api_binary_sensor_state_t, binary_sensor_state)
API_DECL(api_subscribe_logs_req_t, subscribe_logs_req)
API_DECL(api_get_time_resp_t, get_time_resp)
API_DECL(api_sub_adv_req_t, sub_adv_req)
API_DECL(api_raw_advs_resp_t, raw_advs_resp)
API_DECL(api_scanner_set_mode_req_t, scanner_set_mode_req)
API_DECL(api_scanner_state_resp_t, scanner_state_resp)
API_DECL(api_conn_free_resp_t, conn_free_resp)
#undef API_DECL

#ifdef __cplusplus
}
#endif
#endif
