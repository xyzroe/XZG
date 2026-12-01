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
    API_BLE_DEVICE_REQUEST = 68, API_BLE_DEVICE_CONNECTION_RESPONSE = 69,
    API_BLE_GATT_GET_SERVICES_REQUEST = 70, API_BLE_GATT_GET_SERVICES_RESPONSE = 71,
    API_BLE_GATT_GET_SERVICES_DONE_RESPONSE = 72,
    API_BLE_GATT_READ_REQUEST = 73, API_BLE_GATT_READ_RESPONSE = 74,
    API_BLE_GATT_WRITE_REQUEST = 75, API_BLE_GATT_READ_DESCRIPTOR_REQUEST = 76,
    API_BLE_GATT_WRITE_DESCRIPTOR_REQUEST = 77, API_BLE_GATT_NOTIFY_REQUEST = 78,
    API_BLE_GATT_NOTIFY_DATA_RESPONSE = 79, API_BLE_GATT_ERROR_RESPONSE = 82,
    API_BLE_GATT_WRITE_RESPONSE = 83, API_BLE_GATT_NOTIFY_RESPONSE = 84,
    API_BLE_DEVICE_PAIRING_RESPONSE = 85, API_BLE_DEVICE_UNPAIRING_RESPONSE = 86,
    API_BLE_DEVICE_CLEAR_CACHE_RESPONSE = 88,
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
    char project_version[32];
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

/* ---- GATT / device messages ---- */
/* BluetoothDeviceRequest.request_type values */
enum { API_BLE_DEV_CONNECT = 0, API_BLE_DEV_DISCONNECT = 1, API_BLE_DEV_PAIR = 2, API_BLE_DEV_UNPAIR = 3,
       API_BLE_DEV_CONNECT_V3_WITH_CACHE = 4, API_BLE_DEV_CONNECT_V3_WITHOUT_CACHE = 5,
       API_BLE_DEV_CLEAR_CACHE = 6 };

/* Max payload of one GATT read/write/notify value. Longer values are NOT truncated: the decoder
 * fails (false), the encoder fails (-1) if data_len > API_GATT_DATA_MAX. */
#define API_GATT_DATA_MAX 512
/* Decoder/struct bounds for service discovery (extra characteristics/descriptors/services are dropped). */
#define API_GATT_DESCS_MAX 6
#define API_GATT_CHARS_MAX 24
#define API_GATT_SVC_MAX 2 /* services per decoded api_gatt_services_resp_t */
#define API_UUID_STR 37 /* 36 chars + NUL */

/* UUID as on the wire: two uint64 (u[0] = high 64 bits, u[1] = low 64 bits). If short_uuid != 0 the
 * UUID is the 16/32-bit Bluetooth-base UUID short_uuid; the encoder then sends ONLY short_uuid (like ESPHome)
 * and the decoder also fills u[] from it. */
typedef struct { uint64_t u[2]; uint32_t short_uuid; } api_uuid_t;
/* Parse "180f", "0000180f", "0000180F-0000-1000-8000-00805F9B34FB" or 32 hex digits (dashes optional/ignored).
 * 4/8 digits -> short form (short_uuid set, u[] expanded). A full UUID on the Bluetooth base is normalised to
 * its short form. Returns false on bad input. */
bool api_uuid_from_str(api_uuid_t *out, const char *s);
/* Writes shortest form: 4 hex digits (16-bit), 8 (32-bit) or 36-char canonical lower-case 128-bit.
 * cap must be >= API_UUID_STR for long form. Returns length or -1. */
int api_uuid_to_str(const api_uuid_t *id, char *out, size_t cap);
/* Always 36-char canonical form (expands short). */
int api_uuid_to_str128(const api_uuid_t *id, char *out, size_t cap);

typedef struct { uint64_t address; uint32_t request_type; bool has_address_type; uint32_t address_type; } api_ble_device_req_t;
typedef struct { uint64_t address; bool connected; uint32_t mtu; int32_t error; } api_ble_device_conn_resp_t;
typedef struct { uint64_t address; } api_ble_addr_msg_t; /* GetServicesRequest, GetServicesDoneResponse */
typedef struct { uint64_t address; uint32_t handle; } api_ble_handle_msg_t; /* Read/ReadDescriptor req, WriteResponse, NotifyResponse */
typedef struct { uint64_t address; uint32_t handle; uint8_t data[API_GATT_DATA_MAX]; uint16_t data_len; } api_ble_data_msg_t; /* ReadResponse, WriteDescriptor, NotifyData */
typedef struct { uint64_t address; uint32_t handle; bool response; uint8_t data[API_GATT_DATA_MAX]; uint16_t data_len; } api_ble_write_req_t;
typedef struct { uint64_t address; uint32_t handle; bool enable; } api_ble_notify_req_t;
typedef struct { uint64_t address; uint32_t handle; int32_t error; } api_ble_gatt_error_t;
typedef struct { uint64_t address; bool ok; int32_t error; } api_ble_status_resp_t; /* Pairing(paired)/Unpairing/ClearCache(success) */

typedef struct { api_uuid_t uuid; uint32_t handle; } api_gatt_desc_t;
typedef struct { api_uuid_t uuid; uint32_t handle, properties; api_gatt_desc_t descs[API_GATT_DESCS_MAX]; uint8_t n_descs; } api_gatt_char_t;
typedef struct { api_uuid_t uuid; uint32_t handle; api_gatt_char_t chars[API_GATT_CHARS_MAX]; uint8_t n_chars; } api_gatt_service_t;
typedef struct { uint64_t address; api_gatt_service_t svc[API_GATT_SVC_MAX]; uint8_t n_svc; } api_gatt_services_resp_t;

/* Encode as many WHOLE services (svc[0..n)) as fit in cap into one GetServicesResponse (at least one is required,
 * else -1). *consumed = number of services encoded; call again with svc+*consumed for the next message.
 * One service per message: pass n=1. */
int api_enc_gatt_services_fill(uint64_t address, const api_gatt_service_t *svc, size_t n, uint8_t *buf, size_t cap, size_t *consumed);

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
API_DECL(api_ble_device_req_t, ble_device_req)
API_DECL(api_ble_device_conn_resp_t, ble_device_conn_resp)
API_DECL(api_ble_addr_msg_t, ble_addr_msg)
API_DECL(api_ble_handle_msg_t, ble_handle_msg)
API_DECL(api_ble_data_msg_t, ble_data_msg)
API_DECL(api_ble_write_req_t, ble_write_req)
API_DECL(api_ble_notify_req_t, ble_notify_req)
API_DECL(api_ble_gatt_error_t, ble_gatt_error)
API_DECL(api_ble_status_resp_t, ble_status_resp)
API_DECL(api_gatt_services_resp_t, gatt_services_resp)
#undef API_DECL

#ifdef __cplusplus
}
#endif
#endif
