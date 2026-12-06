#!/usr/bin/env python3
"""Generate golden.h from aioesphomeapi.api_pb2. Usage: python gen_golden.py > golden.h"""
import struct
from aioesphomeapi import api_pb2 as p

def raw(addr, rssi, at, data):
    return p.BluetoothLERawAdvertisement(address=addr, rssi=rssi, address_type=at, data=data)

def svc():
    s1 = p.BluetoothGATTService(short_uuid=0x180f, handle=1)
    c = s1.characteristics.add(short_uuid=0x2a19, handle=2, properties=0x12)
    c.descriptors.add(short_uuid=0x2902, handle=3)
    s2 = p.BluetoothGATTService(uuid=[0x6E400001B5A3F393, 0xE0A9E50E24DCCA9E], handle=0x10)
    c2 = s2.characteristics.add(uuid=[0x6E400002B5A3F393, 0xE0A9E50E24DCCA9E], handle=0x11, properties=0x0c)
    c3 = s2.characteristics.add(uuid=[0x6E400003B5A3F393, 0xE0A9E50E24DCCA9E], handle=0x13, properties=0x10)
    c3.descriptors.add(short_uuid=0x2902, handle=0x14)
    c3.descriptors.add(uuid=[0x1111222233334444, 0x5555666677778888], handle=0x15)
    s3 = p.BluetoothGATTService(short_uuid=0x12345678, handle=0x20)
    return s1, s2, s3
s1, s2, s3 = svc()
ADDR = 0xAABBCCDDEEFF
D512 = bytes((i * 7) & 0xFF for i in range(512))

M = {
 "hello_req": p.HelloRequest(client_info="HA", api_version_major=1, api_version_minor=10),
 "hello_resp": p.HelloResponse(api_version_major=1, api_version_minor=10, server_info="XZG 1.0.0", name="xzg-proxy"),
 "connect_req": p.AuthenticationRequest(password="secret"),
 "connect_resp": p.AuthenticationResponse(invalid_password=True),
 "disconnect_req": p.DisconnectRequest(reason=1),
 "device_info_resp": p.DeviceInfoResponse(name="xzg-proxy", mac_address="AA:BB:CC:DD:EE:FF",
    esphome_version="2025.5.0", compilation_time="Nov 30 2026", model="XZG", project_name="xyzroe.xzg",
    project_version="1.0.0", manufacturer="xyzroe", friendly_name="XZG Proxy", bluetooth_proxy_feature_flags=127,
    bluetooth_mac_address="AA:BB:CC:DD:EE:01", api_encryption_supported=True, webserver_port=80, has_deep_sleep=True),
 "list_switch": p.ListEntitiesSwitchResponse(object_id="scan", key=0x11223344, name="BLE Scan", icon="mdi:bluetooth",
    assumed_state=True, entity_category=2, device_class="switch"),
 "list_sensor": p.ListEntitiesSensorResponse(object_id="adv_rate", key=0xA1B2C3D4, name="Adv rate", icon="mdi:radar",
    unit_of_measurement="/s", accuracy_decimals=-1, force_update=True, device_class="frequency", state_class=1, entity_category=2),
 "list_binary_sensor": p.ListEntitiesBinarySensorResponse(object_id="active", key=7, name="Active", device_class="running",
    is_status_binary_sensor=True, icon="mdi:eye", entity_category=2),
 "switch_state": p.SwitchStateResponse(key=0x11223344, state=True),
 "switch_cmd": p.SwitchCommandRequest(key=0x11223344, state=True),
 "sensor_state": p.SensorStateResponse(key=0xA1B2C3D4, state=12.5, missing_state=True),
 "binary_sensor_state": p.BinarySensorStateResponse(key=7, state=True, missing_state=True),
 "subscribe_logs_req": p.SubscribeLogsRequest(level=5, dump_config=True),
 "get_time_resp": p.GetTimeResponse(epoch_seconds=1764500000, timezone="CET-1CEST"),
 "sub_adv_req": p.SubscribeBluetoothLEAdvertisementsRequest(flags=1),
 "raw_advs_resp": p.BluetoothLERawAdvertisementsResponse(advertisements=[
    raw(0xAABBCCDDEEFF, -70, 1, bytes(range(1, 32))), raw(0x112233445566, -5, 2, b"\x02\x01\x06")]),
 "scanner_set_mode_req": p.BluetoothScannerSetModeRequest(mode=1),
 "scanner_state_resp": p.BluetoothScannerStateResponse(state=2, mode=1, configured_mode=1),
 "conn_free_resp": p.BluetoothConnectionsFreeResponse(free=1, limit=3, allocated=[0xAABBCCDDEEFF, 0x112233445566]),
}
M.update({
 "ble_device_req": p.BluetoothDeviceRequest(address=ADDR, request_type=5, has_address_type=True, address_type=1),
 "ble_device_conn_resp": p.BluetoothDeviceConnectionResponse(address=ADDR, connected=True, mtu=247, error=-3),
 "ble_addr_msg": p.BluetoothGATTGetServicesRequest(address=ADDR),
 "gatt_services_resp": p.BluetoothGATTGetServicesResponse(address=ADDR, services=[s1, s2]),
 "gatt_service3": p.BluetoothGATTGetServicesResponse(address=ADDR, services=[s3]),
 "ble_get_services_done": p.BluetoothGATTGetServicesDoneResponse(address=ADDR),
 "ble_handle_msg": p.BluetoothGATTReadRequest(address=ADDR, handle=0x2a),
 "ble_read_desc_req": p.BluetoothGATTReadDescriptorRequest(address=ADDR, handle=0x2b),
 "ble_data_msg": p.BluetoothGATTReadResponse(address=ADDR, handle=0x2a, data=b"\x01\x02\x03"),
 "ble_read_resp_max": p.BluetoothGATTReadResponse(address=ADDR, handle=0x2a, data=D512),
 "ble_write_req": p.BluetoothGATTWriteRequest(address=ADDR, handle=0x2a, response=True, data=b"\xde\xad"),
 "ble_write_desc_req": p.BluetoothGATTWriteDescriptorRequest(address=ADDR, handle=0x2b, data=b"\x01\x00"),
 "ble_write_resp": p.BluetoothGATTWriteResponse(address=ADDR, handle=0x2a),
 "ble_notify_req": p.BluetoothGATTNotifyRequest(address=ADDR, handle=0x2a, enable=True),
 "ble_notify_resp": p.BluetoothGATTNotifyResponse(address=ADDR, handle=0x2a),
 "ble_notify_data": p.BluetoothGATTNotifyDataResponse(address=ADDR, handle=0x2a, data=D512),
 "ble_gatt_error": p.BluetoothGATTErrorResponse(address=ADDR, handle=0x2a, error=-1),
 "ble_status_resp": p.BluetoothDevicePairingResponse(address=ADDR, paired=True, error=5),
 "ble_unpairing_resp": p.BluetoothDeviceUnpairingResponse(address=ADDR, success=True),
 "ble_clear_cache_resp": p.BluetoothDeviceClearCacheResponse(address=ADDR, success=False, error=2),
})
print("/* generated by gen_golden.py from aioesphomeapi.api_pb2 - do not edit */")
for n, m in M.items():
    b = m.SerializeToString()
    print("static const uint8_t gold_%s[] = {%s};" % (n, ",".join("0x%02x" % x for x in b)))
