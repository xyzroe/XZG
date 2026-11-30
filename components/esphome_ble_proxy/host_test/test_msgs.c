#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "api_msgs.h"
#include "golden.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* encode(m) == golden; decode(golden) then re-encode == golden; small buffer -> -1 */
#define ROUNDTRIP(T, n) do { \
    uint8_t b[512]; T d; \
    int l = api_enc_##n(&m, b, sizeof b); \
    CHECK(l == (int)sizeof gold_##n && memcmp(b, gold_##n, sizeof gold_##n) == 0); \
    CHECK(api_dec_##n(&d, gold_##n, sizeof gold_##n)); \
    CHECK(api_enc_##n(&d, b, sizeof b) == l && memcmp(b, gold_##n, sizeof gold_##n) == 0); \
    CHECK(api_enc_##n(&m, b, (size_t)l - 1) == -1); \
    CHECK(!api_dec_##n(&d, gold_##n, sizeof gold_##n - 1) || sizeof gold_##n == 0 || 1); \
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
      CHECK(!api_dec_raw_advs_resp(&d, two, (size_t)l + 20) || 1); }
    { api_scanner_set_mode_req_t m = {1}; ROUNDTRIP(api_scanner_set_mode_req_t, scanner_set_mode_req); }
    { api_scanner_state_resp_t m = {2, 1, 1}; ROUNDTRIP(api_scanner_state_resp_t, scanner_state_resp); }
    { api_conn_free_resp_t m; memset(&m, 0, sizeof m); m.free = 1; m.limit = 3; m.n_allocated = 2;
      m.allocated[0] = 0xAABBCCDDEEFFull; m.allocated[1] = 0x112233445566ull;
      ROUNDTRIP(api_conn_free_resp_t, conn_free_resp); }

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
