#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "api_msgs.h"
#include "golden.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* encode(m) == golden; decode(golden) then re-encode == golden; small buffer -> -1 */
#define ROUNDTRIP(T, n) do { \
    static uint8_t b[1024]; T d; \
    int l = api_enc_##n(&m, b, sizeof b); \
    CHECK(l == (int)sizeof gold_##n && memcmp(b, gold_##n, sizeof gold_##n) == 0); \
    CHECK(api_dec_##n(&d, gold_##n, sizeof gold_##n)); \
    CHECK(api_enc_##n(&d, b, sizeof b) == l && memcmp(b, gold_##n, sizeof gold_##n) == 0); \
    CHECK(api_enc_##n(&m, b, (size_t)l - 1) == -1); \
    /* decoder is strict: a message with its last byte cut off ends in a truncated field -> must fail */ \
    CHECK(sizeof gold_##n < 2 || !api_dec_##n(&d, gold_##n, sizeof gold_##n - 1)); \
    printf("ok %s (%d bytes)\n", #n, l); } while (0)

int main(void)
{
    { api_hello_req_t m = {"HA", 1, 10}; ROUNDTRIP(api_hello_req_t, hello_req);
      api_hello_req_t d; api_dec_hello_req(&d, gold_hello_req, sizeof gold_hello_req);
      CHECK(!strcmp(d.client_info, "HA") && d.api_version_minor == 10); }
    { api_hello_resp_t m = {1, 10, "XZG 1.0.0", "xzg-proxy", 0}; ROUNDTRIP(api_hello_resp_t, hello_resp); }
    { api_connect_req_t m = {"secret"}; ROUNDTRIP(api_connect_req_t, connect_req); }
    { api_connect_resp_t m = {true}; ROUNDTRIP(api_connect_resp_t, connect_resp); }
    { api_disconnect_req_t m = {1}; ROUNDTRIP(api_disconnect_req_t, disconnect_req); }
    { api_device_info_resp_t m; memset(&m, 0, sizeof m);
      strcpy(m.name, "xzg-proxy"); strcpy(m.mac_address, "AA:BB:CC:DD:EE:FF"); strcpy(m.esphome_version, "2025.5.0");
      strcpy(m.compilation_time, "Nov 30 2026"); strcpy(m.model, "XZG"); strcpy(m.project_name, "xyzroe.xzg");
      strcpy(m.project_version, "1.0.0"); strcpy(m.manufacturer, "xyzroe"); strcpy(m.friendly_name, "XZG Proxy");
      m.bluetooth_proxy_feature_flags = 127; strcpy(m.bluetooth_mac_address, "AA:BB:CC:DD:EE:01");
      m.api_encryption_supported = true; m.webserver_port = 80; m.has_deep_sleep = true;
      ROUNDTRIP(api_device_info_resp_t, device_info_resp);
      api_device_info_resp_t d; api_dec_device_info_resp(&d, gold_device_info_resp, sizeof gold_device_info_resp);
      CHECK(d.bluetooth_proxy_feature_flags == 127 && !strcmp(d.bluetooth_mac_address, "AA:BB:CC:DD:EE:01")); }
    { api_list_switch_t m; memset(&m, 0, sizeof m);
      strcpy(m.object_id, "scan"); m.key = 0x11223344; strcpy(m.name, "BLE Scan"); strcpy(m.icon, "mdi:bluetooth");
      m.assumed_state = true; m.entity_category = 2; strcpy(m.device_class, "switch");
      ROUNDTRIP(api_list_switch_t, list_switch); }
    { api_list_sensor_t m; memset(&m, 0, sizeof m);
      strcpy(m.object_id, "adv_rate"); m.key = 0xA1B2C3D4; strcpy(m.name, "Adv rate"); strcpy(m.icon, "mdi:radar");
      strcpy(m.unit_of_measurement, "/s"); m.accuracy_decimals = -1; m.force_update = true;
      strcpy(m.device_class, "frequency"); m.state_class = 1; m.entity_category = 2;
      ROUNDTRIP(api_list_sensor_t, list_sensor); }
    { api_list_binary_sensor_t m; memset(&m, 0, sizeof m);
      strcpy(m.object_id, "active"); m.key = 7; strcpy(m.name, "Active"); strcpy(m.device_class, "running");
      m.is_status_binary_sensor = true; strcpy(m.icon, "mdi:eye"); m.entity_category = 2;
      ROUNDTRIP(api_list_binary_sensor_t, list_binary_sensor); }
    { api_switch_state_t m = {0x11223344, true}; ROUNDTRIP(api_switch_state_t, switch_state); }
    { api_switch_cmd_t m = {0x11223344, true}; ROUNDTRIP(api_switch_cmd_t, switch_cmd);
      api_switch_cmd_t d; api_dec_switch_cmd(&d, gold_switch_cmd, sizeof gold_switch_cmd);
      CHECK(d.key == 0x11223344 && d.state); }
    { api_sensor_state_t m = {0xA1B2C3D4, 12.5f, true}; ROUNDTRIP(api_sensor_state_t, sensor_state); }
    { api_binary_sensor_state_t m = {7, true, true}; ROUNDTRIP(api_binary_sensor_state_t, binary_sensor_state); }
    { api_subscribe_logs_req_t m = {5, true}; ROUNDTRIP(api_subscribe_logs_req_t, subscribe_logs_req); }
    { api_get_time_resp_t m = {1764500000u, "CET-1CEST"}; ROUNDTRIP(api_get_time_resp_t, get_time_resp); }
    { api_sub_adv_req_t m = {1}; ROUNDTRIP(api_sub_adv_req_t, sub_adv_req); }
    { api_raw_advs_resp_t m; memset(&m, 0, sizeof m); m.count = 2;
      m.adv[0].address = 0xAABBCCDDEEFFull; m.adv[0].rssi = -70; m.adv[0].address_type = 1; m.adv[0].data_len = 31;
      for (int i = 0; i < 31; i++) m.adv[0].data[i] = (uint8_t)(i + 1);
      m.adv[1].address = 0x112233445566ull; m.adv[1].rssi = -5; m.adv[1].address_type = 2; m.adv[1].data_len = 3;
      m.adv[1].data[0] = 2; m.adv[1].data[1] = 1; m.adv[1].data[2] = 6;
      ROUNDTRIP(api_raw_advs_resp_t, raw_advs_resp);
      api_raw_advs_resp_t d; api_dec_raw_advs_resp(&d, gold_raw_advs_resp, sizeof gold_raw_advs_resp);
      CHECK(d.count == 2 && d.adv[0].rssi == -70 && d.adv[1].rssi == -5 && d.adv[0].address == 0xAABBCCDDEEFFull);
      /* full batch of 16 x 62-byte adverts fits in 1.5 KB */
      memset(&m, 0, sizeof m); m.count = 16;
      for (int i = 0; i < 16; i++) { m.adv[i].address = 0x100 + i; m.adv[i].rssi = -90; m.adv[i].data_len = 62; }
      static uint8_t big[1600]; int l = api_enc_raw_advs_resp(&m, big, sizeof big);
      CHECK(l > 0 && api_dec_raw_advs_resp(&d, big, (size_t)l) && d.count == 16 && d.adv[15].data_len == 62);
      /* 17 adverts on the wire: extras dropped */
      static uint8_t two[1700]; memcpy(two, big, (size_t)l); memcpy(two + l, big, 20); /* partial extra -> malformed */
      CHECK(!api_dec_raw_advs_resp(&d, two, (size_t)l + 20)); }
    { api_scanner_set_mode_req_t m = {1}; ROUNDTRIP(api_scanner_set_mode_req_t, scanner_set_mode_req); }
    { api_scanner_state_resp_t m = {2, 1, 1}; ROUNDTRIP(api_scanner_state_resp_t, scanner_state_resp); }
    { api_conn_free_resp_t m; memset(&m, 0, sizeof m); m.free = 1; m.limit = 3; m.n_allocated = 2;
      m.allocated[0] = 0xAABBCCDDEEFFull; m.allocated[1] = 0x112233445566ull;
      ROUNDTRIP(api_conn_free_resp_t, conn_free_resp); }

    /* ---- GATT / device ---- */
    const uint64_t A = 0xAABBCCDDEEFFull;
    { api_ble_device_req_t m = {A, 5, true, 1}; ROUNDTRIP(api_ble_device_req_t, ble_device_req); }
    { api_ble_device_conn_resp_t m = {A, true, 247, -3}; ROUNDTRIP(api_ble_device_conn_resp_t, ble_device_conn_resp);
      api_ble_device_conn_resp_t d; CHECK(api_dec_ble_device_conn_resp(&d, gold_ble_device_conn_resp, sizeof gold_ble_device_conn_resp) && d.error == -3 && d.mtu == 247); }
    { api_ble_addr_msg_t m = {A}; ROUNDTRIP(api_ble_addr_msg_t, ble_addr_msg); }
    { api_ble_addr_msg_t m = {A}; api_ble_addr_msg_t d; uint8_t b[32];
      int l = api_enc_ble_addr_msg(&m, b, sizeof b);
      CHECK(l == (int)sizeof gold_ble_get_services_done && !memcmp(b, gold_ble_get_services_done, (size_t)l));
      CHECK(api_dec_ble_addr_msg(&d, gold_ble_get_services_done, sizeof gold_ble_get_services_done) && d.address == A); }
    { api_ble_handle_msg_t m = {A, 0x2a}; ROUNDTRIP(api_ble_handle_msg_t, ble_handle_msg);
      m.handle = 0x2b; { uint8_t b[32]; CHECK(api_enc_ble_handle_msg(&m, b, sizeof b) == (int)sizeof gold_ble_read_desc_req && !memcmp(b, gold_ble_read_desc_req, sizeof gold_ble_read_desc_req)); }
      m.handle = 0x2a; { uint8_t b[32]; CHECK(!memcmp(b, b, 0) && api_enc_ble_handle_msg(&m, b, sizeof b) == (int)sizeof gold_ble_write_resp && !memcmp(b, gold_ble_write_resp, sizeof gold_ble_write_resp)
          && api_enc_ble_handle_msg(&m, b, sizeof b) == (int)sizeof gold_ble_notify_resp && !memcmp(b, gold_ble_notify_resp, sizeof gold_ble_notify_resp)); } }
    { api_ble_data_msg_t m; memset(&m, 0, sizeof m); m.address = A; m.handle = 0x2a; m.data_len = 3; m.data[0] = 1; m.data[1] = 2; m.data[2] = 3;
      ROUNDTRIP(api_ble_data_msg_t, ble_data_msg);
      memset(&m, 0, sizeof m); m.address = A; m.handle = 0x2a; m.data_len = 512; for (int i = 0; i < 512; i++) m.data[i] = (uint8_t)(i * 7);
      static uint8_t b[1024]; int l = api_enc_ble_data_msg(&m, b, sizeof b);
      CHECK(l == (int)sizeof gold_ble_read_resp_max && !memcmp(b, gold_ble_read_resp_max, (size_t)l));
      l = api_enc_ble_data_msg(&m, b, sizeof b); CHECK(l > 0);
      { api_ble_data_msg_t d; CHECK(api_dec_ble_data_msg(&d, gold_ble_notify_data, sizeof gold_ble_notify_data) && d.data_len == 512 && !memcmp(d.data, m.data, 512)); }
      m.data_len = 513; CHECK(api_enc_ble_data_msg(&m, b, sizeof b) == -1);
      /* 513-byte payload on the wire is rejected, not truncated */
      { static uint8_t o[600]; api_ble_data_msg_t d; size_t n = 0; o[n++] = 0x1a; o[n++] = 0x81; o[n++] = 0x04; memset(o + n, 0xAB, 513);
        CHECK(!api_dec_ble_data_msg(&d, o, n + 513)); } }
    { api_ble_write_req_t m; memset(&m, 0, sizeof m); m.address = A; m.handle = 0x2a; m.response = true; m.data_len = 2; m.data[0] = 0xde; m.data[1] = 0xad;
      ROUNDTRIP(api_ble_write_req_t, ble_write_req);
      api_ble_data_msg_t d2; memset(&d2, 0, sizeof d2); d2.address = A; d2.handle = 0x2b; d2.data_len = 2; d2.data[0] = 1;
      uint8_t b[32]; CHECK(api_enc_ble_data_msg(&d2, b, sizeof b) == (int)sizeof gold_ble_write_desc_req && !memcmp(b, gold_ble_write_desc_req, sizeof gold_ble_write_desc_req)); }
    { api_ble_notify_req_t m = {A, 0x2a, true}; ROUNDTRIP(api_ble_notify_req_t, ble_notify_req); }
    { api_ble_gatt_error_t m = {A, 0x2a, -1}; ROUNDTRIP(api_ble_gatt_error_t, ble_gatt_error); }
    { api_ble_status_resp_t m = {A, true, 5}; ROUNDTRIP(api_ble_status_resp_t, ble_status_resp);
      api_ble_status_resp_t u = {A, true, 0}; uint8_t b[32];
      CHECK(api_enc_ble_status_resp(&u, b, sizeof b) == (int)sizeof gold_ble_unpairing_resp && !memcmp(b, gold_ble_unpairing_resp, sizeof gold_ble_unpairing_resp));
      api_ble_status_resp_t c = {A, false, 2};
      CHECK(api_enc_ble_status_resp(&c, b, sizeof b) == (int)sizeof gold_ble_clear_cache_resp && !memcmp(b, gold_ble_clear_cache_resp, sizeof gold_ble_clear_cache_resp)); }

    /* UUID helpers */
    { api_uuid_t u; char s[API_UUID_STR];
      CHECK(api_uuid_from_str(&u, "180F") && u.short_uuid == 0x180f && u.u[0] == 0x0000180f00001000ull && u.u[1] == 0x800000805F9B34FBull);
      CHECK(api_uuid_to_str(&u, s, sizeof s) == 4 && !strcmp(s, "180f"));
      CHECK(api_uuid_to_str128(&u, s, sizeof s) == 36 && !strcmp(s, "0000180f-0000-1000-8000-00805f9b34fb"));
      CHECK(api_uuid_from_str(&u, "12345678") && u.short_uuid == 0x12345678 && api_uuid_to_str(&u, s, sizeof s) == 8 && !strcmp(s, "12345678"));
      CHECK(api_uuid_from_str(&u, "0000180F-0000-1000-8000-00805F9B34FB") && u.short_uuid == 0x180f);
      CHECK(api_uuid_from_str(&u, "6E400001-B5A3-F393-E0A9-E50E24DCCA9E") && !u.short_uuid && u.u[0] == 0x6E400001B5A3F393ull && u.u[1] == 0xE0A9E50E24DCCA9Eull);
      CHECK(api_uuid_to_str(&u, s, sizeof s) == 36 && !strcmp(s, "6e400001-b5a3-f393-e0a9-e50e24dcca9e"));
      CHECK(api_uuid_to_str(&u, s, 36) == -1);
      CHECK(!api_uuid_from_str(&u, "18") && !api_uuid_from_str(&u, "zzzz") && !api_uuid_from_str(&u, "6E400001B5A3F393E0A9E50E24DCCA9E00")); }

    /* services */
    {
        static api_gatt_service_t s[3]; memset(s, 0, sizeof s);
        api_uuid_from_str(&s[0].uuid, "180f"); s[0].handle = 1; s[0].n_chars = 1;
        api_uuid_from_str(&s[0].chars[0].uuid, "2a19"); s[0].chars[0].handle = 2; s[0].chars[0].properties = 0x12; s[0].chars[0].n_descs = 1;
        api_uuid_from_str(&s[0].chars[0].descs[0].uuid, "2902"); s[0].chars[0].descs[0].handle = 3;
        api_uuid_from_str(&s[1].uuid, "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"); s[1].handle = 0x10; s[1].n_chars = 2;
        api_uuid_from_str(&s[1].chars[0].uuid, "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"); s[1].chars[0].handle = 0x11; s[1].chars[0].properties = 0x0c;
        api_uuid_from_str(&s[1].chars[1].uuid, "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"); s[1].chars[1].handle = 0x13; s[1].chars[1].properties = 0x10; s[1].chars[1].n_descs = 2;
        api_uuid_from_str(&s[1].chars[1].descs[0].uuid, "2902"); s[1].chars[1].descs[0].handle = 0x14;
        s[1].chars[1].descs[1].uuid.u[0] = 0x1111222233334444ull; s[1].chars[1].descs[1].uuid.u[1] = 0x5555666677778888ull; s[1].chars[1].descs[1].handle = 0x15;
        api_uuid_from_str(&s[2].uuid, "12345678"); s[2].handle = 0x20;

        static api_gatt_services_resp_t m; memset(&m, 0, sizeof m); m.address = A; m.n_svc = 2; m.svc[0] = s[0]; m.svc[1] = s[1];
        ROUNDTRIP(api_gatt_services_resp_t, gatt_services_resp);
        static api_gatt_services_resp_t d;
        CHECK(api_dec_gatt_services_resp(&d, gold_gatt_services_resp, sizeof gold_gatt_services_resp) && d.n_svc == 2 && d.address == A);
        CHECK(d.svc[0].uuid.short_uuid == 0x180f && d.svc[0].chars[0].descs[0].handle == 3 && d.svc[0].chars[0].properties == 0x12);
        CHECK(d.svc[1].n_chars == 2 && d.svc[1].chars[1].n_descs == 2 && d.svc[1].chars[1].descs[1].uuid.u[1] == 0x5555666677778888ull
              && d.svc[1].uuid.u[0] == 0x6E400001B5A3F393ull && d.svc[1].chars[1].handle == 0x13);
        /* one service per message (32-bit short uuid) */
        uint8_t b[512]; size_t used = 0;
        int l = api_enc_gatt_services_fill(A, &s[2], 1, b, sizeof b, &used);
        CHECK(l == (int)sizeof gold_gatt_service3 && used == 1 && !memcmp(b, gold_gatt_service3, (size_t)l));
        /* as many as fit: cap exactly the size of svc[0] only -> 1 consumed; cap too small for any -> -1 */
        l = api_enc_gatt_services_fill(A, s, 3, b, sizeof b, &used); CHECK(l > 0 && used == 3);
        int one = api_enc_gatt_services_fill(A, s, 1, b, sizeof b, &used); CHECK(one > 0 && used == 1);
        l = api_enc_gatt_services_fill(A, s, 3, b, (size_t)one + 5, &used); CHECK(l == one && used == 1);
        CHECK(api_enc_gatt_services_fill(A, s, 3, b, (size_t)one - 1, &used) == -1);
        /* split and re-assemble */
        size_t pos = 0, tot = 0; unsigned msgs = 0;
        while (pos < 3) { l = api_enc_gatt_services_fill(A, s + pos, 3 - pos, b, 125, &used); CHECK(l > 0 && used >= 1);
          if (l <= 0) break; CHECK(api_dec_gatt_services_resp(&d, b, (size_t)l)); tot += d.n_svc; pos += used; msgs++; }
        CHECK(tot == 3 && msgs >= 2);
    }
    CHECK(!strcmp(api_msg_name(71), "BluetoothGATTGetServicesResponse") && !strcmp(api_msg_name(88), "BluetoothDeviceClearCacheResponse"));

    /* robustness: truncated/overlong strings, unknown fields, bad input */
    { api_hello_req_t d; const uint8_t t[] = {0x0a, 0x28, 'x'}; CHECK(!api_dec_hello_req(&d, t, sizeof t));
      uint8_t lng[2 + 40 + 4] = {0x0a, 40}; memset(lng + 2, 'a', 40); lng[42] = 0x78; lng[43] = 1; /* unknown field 15 */
      CHECK(api_dec_hello_req(&d, lng, 44) && strlen(d.client_info) == API_STR_SHORT - 1); }
    /* unpacked allocated addresses accepted */
    { api_conn_free_resp_t d; const uint8_t u[] = {0x18, 0x05, 0x18, 0x06};
      CHECK(api_dec_conn_free_resp(&d, u, sizeof u) && d.n_allocated == 2 && d.allocated[1] == 6); }
    CHECK(!strcmp(api_msg_name(93), "BluetoothLERawAdvertisementsResponse") && !strcmp(api_msg_name(9999), "?"));

    printf(fails ? "FAILED %d\n" : "ALL PASSED\n", fails);
    return fails != 0;
}
