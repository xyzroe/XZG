# ESPHome Native API: server-side spec for a Bluetooth proxy

Implementer spec for the SERVER (the device) of the ESPHome Native API, limited to what a Bluetooth proxy needs.
Clean-room sources only: `aioesphomeapi` (MIT; `api.proto`, `model.py`, `client.py`, `connection.py`, `_frame_helper/noise.py`, `core.py`,
fetched from `main` on 2026-11-30 into `/tmp/spec/`) and https://developers.esphome.io/architecture/api/protocol_details/.
Anything not read directly from those sources is marked **UNVERIFIED**.

## 0. Protobuf wire basics (proto3)
- Tag = `(field_number << 3) | wire_type`. Wire types: 0 varint, 1 fixed64, 2 length-delimited, 5 fixed32.
- `uint32/uint64/bool/enum/int32`: varint (`int32` negative = 10-byte two's complement varint). `sint32`: zigzag varint. `fixed32`: 4 bytes LE.
  `string/bytes/sub-message/packed repeated`: tag, varint length, bytes.
- Fields with the default value (0, false, empty) are omitted, except where `(force)=true` (ESPHome always writes them; decoders accept both).
  A decoder must skip unknown fields. `repeated uint64` (proto3) is **packed** by default: one length-delimited field with concatenated varints.

## 1. Framing

### 1.1 Plaintext (indicator 0x00)
`[0x00][varint payload_len][varint msg_type][payload]`. `payload_len` counts only the protobuf body (not type, not header). Type is a varint (max 65535).
Zero-length body = just `00 00 <type>`.

Worked example: client HelloRequest (id 1) `client_info="HA"`, `api_version_major=1`, `api_version_minor=10`:
- body: `0A 02 48 41` (field 1 string) `10 01` (field 2 = 1) `18 0A` (field 3 = 10) = 8 bytes
- frame: `00 08 01 0A 02 48 41 10 01 18 0A`
- PingRequest (id 7, empty): `00 00 07`. PingResponse: `00 00 08`.
- Message with type id 150 (varint `96 01`) and 3-byte body: `00 03 96 01 xx xx xx`.

### 1.2 Noise (indicator 0x01)
Frame: `[0x01][u16 BE length][length bytes]`. The length is NOT encrypted. All multi-byte header values are big-endian.
Protocol name `Noise_NNpsk0_25519_ChaChaPoly_SHA256`, protocol byte `0x01` (the only one defined). The server is the **responder**.
Prologue: the 14 bytes `"NoiseAPIInit" 00 00` (`4E 6F 69 73 65 41 50 49 49 6E 69 74 00 00`). PSK = 32 raw bytes (the config key is base64 of 32 bytes).
Library note: the client uses the `noiseprotocol` Python package; standard Noise (rev 34) with psk0 modifier; nonce = 4 zero bytes + 8-byte LE counter
for ChaChaPoly (standard Noise rule; **UNVERIFIED** against the Python lib, but this is the Noise spec definition).

Sequence (client = C, server = S):
1. C -> S, **client hello**: `01 00 00` (indicator, length 0; empty frame, from `NOISE_HELLO`). Servers must accept it.
2. C -> S, **handshake frame**: `01 [len] 00 [noise message 1]`. Leading byte 0x00 = "no error". Noise message 1 = `e` (32 bytes) + tag(16) over empty payload (psk0 encrypts nothing but mixes psk, tag 16) = 48 bytes, so len = 49 (**the 48 is derived from the pattern, UNVERIFIED on the wire**). The client sends hello and handshake in one TCP push, so the server may receive them together.
3. S -> C, **server hello**: `01 [len] 01 <node name> 00 <mac string> 00`. Byte 0x01 = chosen protocol. Name = `DeviceInfo.name`, MAC = pretty "AA:BB:CC:DD:EE:FF" string (17 chars; added ESPHome 2025.4). Doc example: `01 00 1C 01 "esphome" 00 "12:34:56:78:9A:BC" 00`. The client may compare the name with the expected name, and HA uses the MAC to identify the device, so send both.
4. S -> C, **handshake reply**: `01 [len] 00 [noise message 2]` (`e` 32 bytes + 16-byte tag = 48 bytes; len 49). On wrong key/MAC failure send instead `01 [len] 01 "Handshake MAC failure"` and close. Other rejection texts used by ESPHome: `Bad indicator byte`, `Bad handshake packet len`, `Empty handshake message`, `Bad handshake error byte`, `Handshake error`.
5. Handshake is complete. Both sides split cipher states: client->server cipher decrypts what the client sent. Counters start at 0 for each direction.

Data frame after the handshake: `[0x01][u16 BE size]` followed by `size` bytes = ChaCha20-Poly1305 ciphertext of
`[u16 BE msg_type][u16 BE data_len][protobuf body]` + 16-byte tag; empty AD. `size = 4 + data_len + 16`. Max body 65535.
Doc example (type 8, len 6) shows size `00 0E`; **that example in the docs looks inconsistent (14 vs 4+6+16=26), do not copy it; follow `size = 4 + data_len + 16`** (UNVERIFIED which is right; aioesphomeapi `make_noise_packets` computes `frame_len = len(encrypt(header+data))`, which is 4+data_len+16).
Failed decrypt after handshake: close the TCP connection silently (no error frame).

**Unprovisioned devices** (`api_encryption_provisionable`, DeviceInfo field 26): accept the all-zero PSK. Not needed for this project.
Detection (server): a plaintext client sends `0x00` first, a Noise client `0x01`. If encryption is configured and the first byte is 0x00, close. If plaintext only and 0x01 arrives, close.

## 2. Connection lifecycle (what current Home Assistant does)
TCP port **6053**. Advertise mDNS `_esphomelib._tcp` on 6053 with TXT: `mac`, `version`, `platform`, `board`, `network`, and when encrypted `api_encryption=Noise_NNpsk0_25519_ChaChaPoly_SHA256` (TXT keys **UNVERIFIED**, not read from the given sources; check them against the dev docs before use).

1. (Noise handshake if configured, section 1.2.)
2. C -> `HelloRequest` (1): `client_info`, `api_version_major/minor`. S -> `HelloResponse` (2). Client rejects `major > 2`; if the name mismatch it fails. Password auth (ids 3, 4) was removed in 2026.1.0: never implement; no `Connect`/auth step exists anymore (older clients may still send `ConnectRequest`/`AuthenticationRequest` id 3; answering `AuthenticationResponse` id 4 with `invalid_password=false` is harmless, **UNVERIFIED** whether any current client still sends it).
3. C -> `DeviceInfoRequest` (9). S -> `DeviceInfoResponse` (10). Then, if announced version >= 1.15, C -> `DeviceCapabilitiesRequest` (149), S -> `DeviceCapabilitiesResponse` (150) (client reads BLE flags + MAC from it and ignores the DeviceInfo fields).
4. C -> `ListEntitiesRequest` (11). S sends zero or more `ListEntities*Response` then `ListEntitiesDoneResponse` (19, empty). A pure proxy sends only Done.
5. C -> `SubscribeStatesRequest` (20). No reply required when there are no entities.
6. C -> `SubscribeLogsRequest` (28: `level`=1 enum LogLevel, `dump_config`=2 bool). Optional: ignore, or answer with `SubscribeLogsResponse` (29: `level`=1, `message`=3 bytes). Sending nothing is acceptable (**UNVERIFIED**; HA sends it when logs are viewed).
7. C -> `SubscribeHomeAssistantStatesRequest` (38) and `SubscribeHomeassistantServicesRequest` (34): empty; server sends nothing if it has no subscriptions.
8. Server -> `GetTimeRequest` (36, empty) optional; client answers `GetTimeResponse` (37: `epoch_seconds`=1 fixed32, `timezone`=2 string deprecated, `parsed_timezone`=3). Not needed for BLE.
9. BLE: C -> `SubscribeBluetoothConnectionsFreeRequest` (80), `SubscribeBluetoothLEAdvertisementsRequest` (66, flags raw), scanner state is pushed (126) (**HA subscribes to scanner state implicitly; see section 4**).
10. Keepalive: HA (aioesphomeapi) pings `PingRequest` (7) every ~20 s and disconnects if no reply (default keepalive 20 s, timeout 90 s: **UNVERIFIED numbers**; `HelloResponse.keepalive_interval`=5 can change it). The server must answer PingRequest with PingResponse (8) at once. Server may also ping; a client not answering within ~1.5x interval should be dropped.
11. `DisconnectRequest` (5, field 1 `reason`) / `DisconnectResponse` (6): whoever receives one replies with DisconnectResponse then closes the socket. Also close on TCP errors.
12. `DeviceInfoRequest` and `HelloRequest` may arrive in any order after the handshake; only Hello must be first. Messages other than Hello before Hello: close.

### Version to announce
Announce **API 1.10** at minimum for BLE (raw adverts + `bluetooth_proxy_feature_flags` field exist since 1.9; V3 connect; 1.10 is the version of ESPHome 2023.x proxies). Reasonable default: `1.10` (simple: client then reads DeviceInfo flags, not DeviceCapabilities, and we never need short UUIDs). If you announce >= 1.12 the server must understand short_uuid (the client tolerates both, **UNVERIFIED**; when the server sends 128-bit `uuid` always, it is correct for every version). If you announce >= 1.15 you MUST implement id 149/150. `server_info` = any string (<=32), e.g. `"XZG 1.0.0"`.

### DeviceInfoResponse (id 10), fields to send
| # | type | name | send |
|---|------|------|------|
| 1 | bool | uses_password | false (omit) |
| 2 | string | name | node name (<=31) |
| 3 | string | mac_address | WiFi/Ethernet MAC "AA:BB:CC:DD:EE:FF" |
| 4 | string | esphome_version | e.g. `"2025.5.0"`; HA warns if too old to support some features (**UNVERIFIED** minimum) |
| 5 | string | compilation_time | any, <=25 |
| 6 | string | model | board name |
| 7 | bool | has_deep_sleep | false |
| 8,9 | string | project_name, project_version | optional; project name must look `vendor.name` |
| 10 | uint32 | webserver_port | 0 |
| 11 | uint32 | legacy_bluetooth_proxy_version | deprecated; send 0 (ignored for >= 1.9) |
| 12 | string | manufacturer | e.g. "xyzroe" (<=20) |
| 13 | string | friendly_name | |
| 14 | uint32 | legacy_voice_assistant_version | 0 |
| 15 | uint32 | **bluetooth_proxy_feature_flags** | bitmask below |
| 16 | string | suggested_area | optional |
| 17 | uint32 | voice_assistant_feature_flags | 0 |
| 18 | string | **bluetooth_mac_address** | the BLE (radio) MAC "AA:BB:CC:DD:EE:FF" (BT MAC = base MAC + 2 on ESP32) |
| 19 | bool | api_encryption_supported | true if Noise is on (lets HA offer key rotation) |
| 20,21 | repeated | devices, areas | omit |
| 23,24,25 | | zwave/serial proxy | omit |
| 26 | bool | api_encryption_provisionable | false |
| 27 | bool | api_outgoing_connection_supported | false |
(Fields 22 not present/other fields not needed: **UNVERIFIED** that there is no required field I did not list; the file has more optional fields between 21 and 23.)

`DeviceCapabilitiesResponse` (150), only if announcing >= 1.15: field 1 `bluetooth_proxy` = `BluetoothProxyCapabilities{ feature_flags=1 uint32, mac_address=2 string }`.

### bluetooth_proxy_feature_flags bits (`BluetoothProxyFeature`)
| bit | value | name | set when |
|-----|-------|------|----------|
| 0 | 0x01 | PASSIVE_SCAN | scanning supported (always) |
| 1 | 0x02 | ACTIVE_CONNECTIONS | GATT connections supported |
| 2 | 0x04 | REMOTE_CACHING | server accepts CONNECT_V3_WITH/WITHOUT_CACHE (**required by the client for any connect**) |
| 3 | 0x08 | PAIRING | pair/unpair implemented |
| 4 | 0x10 | CACHE_CLEARING | clear-cache request implemented |
| 5 | 0x20 | RAW_ADVERTISEMENTS | sends 93; **HA requires this** |
| 6 | 0x40 | FEATURE_STATE_AND_MODE | sends scanner state (126) and accepts set-mode (127); needed for active/passive switching in HA |
| 7 | 0x80 | CONNECTION_PARAMS_SETTING | handles 145/146 (not planned) |
Active proxy with everything: 1+2+4+8+16+32+64 = **127 (0x7F)**. Observer-only (no connections): 0x01|0x20|0x40 = **0x61**.

## 3. Messages
All ids are from `api.proto`. `SOURCE_CLIENT` = client->device (decode), `SOURCE_SERVER` = device->client (encode).

### Base
| msg | id | dir | fields |
|-----|----|-----|--------|
| HelloRequest | 1 | C | 1 string client_info; 2 uint32 api_version_major; 3 uint32 api_version_minor; (4 bool outgoing_connection_target, ignore) |
| HelloResponse | 2 | S | 1 uint32 api_version_major; 2 uint32 api_version_minor; 3 string server_info; 4 string name; (5 uint32 keepalive_interval, optional) |
| DisconnectRequest | 5 | both | 1 enum DisconnectReason reason (0 unspecified, 1 provisioning closed) |
| DisconnectResponse | 6 | both | empty |
| PingRequest / PingResponse | 7 / 8 | both | empty |
| DeviceInfoRequest | 9 | C | empty |
| DeviceInfoResponse | 10 | S | section 2 |
| ListEntitiesRequest | 11 | C | empty |
| ListEntitiesDoneResponse | 19 | S | empty |
| SubscribeStatesRequest | 20 | C | empty |
| SubscribeLogsRequest | 28 | C | 1 enum LogLevel level (0 none, 1 error, 2 warn, 3 info, 4 config, 5 debug, 6 verbose, 7 very verbose); 2 bool dump_config |
| SubscribeLogsResponse | 29 | S | 1 LogLevel level; 3 bytes message |
| SubscribeHomeassistantServicesRequest | 34 | C | empty |
| GetTimeRequest / GetTimeResponse | 36 / 37 | S / C | see section 2 |
| SubscribeHomeAssistantStatesRequest | 38 | C | empty |
| DeviceCapabilitiesRequest / Response | 149 / 150 | C / S | only if >= 1.15 |

### BLE messages
Address = 48-bit MAC as `uint64` (MSB-first: `AA:BB:CC:DD:EE:FF` = 0xAABBCCDDEEFF). `address_type`: 0 public, 1 random (NimBLE `BLE_ADDR_PUBLIC=0`, `BLE_ADDR_RANDOM=1`), 2/3 resolvable-private variants (field comment `max_value = 4` => 0..4 accepted).

| msg | id | dir | fields |
|-----|----|-----|--------|
| SubscribeBluetoothLEAdvertisementsRequest | 66 | C | 1 uint32 flags (bit0 = RAW_ADVERTISEMENTS `BluetoothProxySubscriptionFlag`) |
| UnsubscribeBluetoothLEAdvertisementsRequest | 87 | C | empty |
| BluetoothLERawAdvertisementsResponse | 93 | S | 1 repeated BluetoothLERawAdvertisement advertisements |
| BluetoothLERawAdvertisement (sub-msg) | - | | 1 uint64 address (force); 2 sint32 rssi (force, zigzag); 3 uint32 address_type; 4 bytes data (<= 62 bytes) |
| BluetoothLEAdvertisementResponse (non-raw, id 67) | 67 | S | **removed in ESPHome 2025.8, do not implement**; 1 uint64 address; 2 bytes name; 3 sint32 rssi; 4 repeated string service_uuids; 5/6 repeated BluetoothServiceData service_data/manufacturer_data; 7 uint32 address_type |
| BluetoothDeviceRequest | 68 | C | 1 uint64 address; 2 enum request_type; 3 bool has_address_type (deprecated, but current clients send true); 4 uint32 address_type |
| BluetoothDeviceConnectionResponse | 69 | S | 1 uint64 address; 2 bool connected; 3 uint32 mtu; 4 int32 error |
| BluetoothGATTGetServicesRequest | 70 | C | 1 uint64 address |
| BluetoothGATTGetServicesResponse | 71 | S | 1 uint64 address; 2 repeated BluetoothGATTService services |
| BluetoothGATTGetServicesDoneResponse | 72 | S | 1 uint64 address |
| BluetoothGATTReadRequest | 73 | C | 1 uint64 address; 2 uint32 handle |
| BluetoothGATTReadResponse | 74 | S | 1 uint64 address; 2 uint32 handle; 3 bytes data |
| BluetoothGATTWriteRequest | 75 | C | 1 uint64 address; 2 uint32 handle; 3 bool response; 4 bytes data |
| BluetoothGATTReadDescriptorRequest | 76 | C | 1 address; 2 handle |
| BluetoothGATTWriteDescriptorRequest | 77 | C | 1 address; 2 handle; 3 bytes data |
| BluetoothGATTNotifyRequest | 78 | C | 1 uint64 address; 2 uint32 handle; 3 bool enable |
| BluetoothGATTNotifyDataResponse | 79 | S | 1 uint64 address; 2 uint32 handle; 3 bytes data |
| SubscribeBluetoothConnectionsFreeRequest | 80 | C | empty |
| BluetoothConnectionsFreeResponse | 81 | S | 1 uint32 free; 2 uint32 limit; 3 repeated uint64 allocated (packed; addresses of busy slots, skip zeros) |
| BluetoothGATTErrorResponse | 82 | S | 1 uint64 address; 2 uint32 handle; 3 int32 error |
| BluetoothGATTWriteResponse | 83 | S | 1 uint64 address; 2 uint32 handle |
| BluetoothGATTNotifyResponse | 84 | S | 1 uint64 address; 2 uint32 handle |
| BluetoothDevicePairingResponse | 85 | S | 1 uint64 address; 2 bool paired; 3 int32 error |
| BluetoothDeviceUnpairingResponse | 86 | S | 1 uint64 address; 2 bool success; 3 int32 error |
| BluetoothDeviceClearCacheResponse | 88 | S | 1 uint64 address; 2 bool success; 3 int32 error |
| BluetoothScannerStateResponse | 126 | S | 1 enum state; 2 enum mode; 3 enum configured_mode |
| BluetoothScannerSetModeRequest | 127 | C | 1 enum mode |
| BluetoothSetConnectionParamsRequest | 145 | C | 1 address; 2 min_interval (1.25 ms); 3 max_interval; 4 latency; 5 timeout (10 ms). Flag 0x80; not planned |
| BluetoothSetConnectionParamsResponse | 146 | S | 1 address; 2 int32 error |

Write-without-response: there is **no separate message**; `BluetoothGATTWriteRequest.response=false` means write-without-response, the device sends no `BluetoothGATTWriteResponse` (**UNVERIFIED** from the proto; behaviour matches ESPHome docs memory only). Descriptor writes (77) are acknowledged with `BluetoothGATTWriteResponse` (83) (**UNVERIFIED**). A read descriptor (76) is answered with `BluetoothGATTReadResponse` (74) (**UNVERIFIED**).

Service tree messages:
- `BluetoothGATTService`: 1 repeated uint64 uuid (exactly 2 values = high64, low64 of the 128-bit UUID, packed); 2 uint32 handle; 3 repeated BluetoothGATTCharacteristic characteristics; 4 uint32 short_uuid (client >= 1.12; then `uuid` omitted).
- `BluetoothGATTCharacteristic`: 1 repeated uint64 uuid; 2 uint32 handle; 3 uint32 properties; 4 repeated BluetoothGATTDescriptor descriptors; 5 uint32 short_uuid.
- `BluetoothGATTDescriptor`: 1 repeated uint64 uuid; 2 uint32 handle; 3 uint32 short_uuid.
- UUID split: UUID `0000180F-0000-1000-8000-00805F9B34FB` -> uuid[0] = 0x0000180F00001000 (upper 8 bytes, big-endian), uuid[1] = 0x800000805F9B34FB. 16-bit UUIDs may be expanded with the Bluetooth base UUID (always valid; short_uuid is an optimisation). (Split order high-first is **UNVERIFIED** in the proto; it is the ESPHome convention; verify with a python test.)
- `properties`: standard GATT characteristic property bits: 0x01 broadcast, 0x02 read, 0x04 write no response, 0x08 write, 0x10 notify, 0x20 indicate, 0x40 signed write, 0x80 extended (BLE spec values; **UNVERIFIED** in the given sources, but ESPHome passes the stack's bits).
- Stream: GetServices -> one or more `GetServicesResponse` (ESPHome sends one service per message to keep messages small; each frame < ~ 1 KB advisable) -> `GetServicesDone`.

Enums:
- `BluetoothDeviceRequestType`: 0 CONNECT (deprecated, removed), 1 DISCONNECT, 2 PAIR, 3 UNPAIR, 4 CONNECT_V3_WITH_CACHE, 5 CONNECT_V3_WITHOUT_CACHE, 6 CLEAR_CACHE.
- `BluetoothScannerState`: 0 IDLE, 1 STARTING, 2 RUNNING, 3 FAILED, 4 STOPPING, 5 STOPPED.
- `BluetoothScannerMode`: 0 PASSIVE, 1 ACTIVE.

## 4. Behaviour rules

### Raw advertisements
- Client subscribes with id 66 `flags=1` (raw). Send **only** id 93 messages (id 67 no longer exists in clients; the client wrapper only listens for 93). One subscriber at a time is assumed (ESPHome allows only one API connection subscribed; the second subscriber replaces/unsubscribes the first; **UNVERIFIED**).
- `data` = the raw advertising payload followed by the scan response payload, concatenated (<= 62 bytes: 31 + 31). Do not exceed 62 bytes; truncate longer.
- Batch: ESPHome packs up to `BLUETOOTH_PROXY_ADVERTISEMENT_BATCH_SIZE` = **16** adverts per message and flushes on a timer (~100 ms) or when full (batch size 16 is from memory of ESPHome source, **UNVERIFIED**). Each advert encoded size is at most ~ 8+2+2+... = address 7 bytes + rssi 2 + type 2 + data 64 = about 80 bytes, so a batch is <= ~1.3 KB.
- RSSI is `sint32` (zigzag): rssi -70 encodes as 139 (`0x8B 0x01`).
- Advertisement for the same device may be repeated; HA dedups. Our own dedupe/filters are allowed (it is a proxy feature, not protocol).
- The unsubscribe (87) or disconnect of the client stops sending. When the last subscriber leaves the scanner may stop.

### Scanner state / mode
- On subscribe (66), and whenever state changes, send `BluetoothScannerStateResponse`: `state` (2 = RUNNING while scanning), `mode` (current), `configured_mode` (configured; HA toggles via 127). With flag 0x40 set, HA sends `BluetoothScannerSetModeRequest` (mode 0/1) to switch active/passive; reply by restarting the scan in that mode and sending 126 with the new state. Also send it right after Hello/ListEntities if the client subscribed (**UNVERIFIED** exact trigger: the proto doesn't have a subscribe message for scanner state; aioesphomeapi `subscribe_bluetooth_scanner_state` just registers a callback and the device pushes 126 when connected/subscribed to adverts).
- Active connection in progress: ESPHome stops the scan while connecting (stack limitation) and restarts it after; with NimBLE on ESP32 classic expect the same.

### Connections
- `BluetoothConnectionsFreeResponse` (81): send on subscribe (80) and after every slot change. `limit` = max slots (e.g. 3; ESP32 limit 3-4 is ESPHome's choice; ours 1..4), `free` = limit - used, `allocated` = addresses in use (packed varints). HA uses this to pick the proxy with a free slot and a better RSSI; a slot is reserved by HA for the connect attempt, so free must be accurate.
- Connect (68 with type 4 or 5): `has_address_type=true`, `address_type` must be used verbatim for the connect (public/random: NimBLE address type). `address_type` is mandatory for current clients (they refuse to connect without it). Type 4 `WITH_CACHE`: client has services cached, so the device must not send services unless asked and may keep its own cache; type 5 `WITHOUT_CACHE`: client has none; after connect the client sends GetServices, and the device may free its service list after sending (memory saver, ESPHome does that).
- Reply `BluetoothDeviceConnectionResponse`: `connected=true`, `mtu` (the negotiated ATT MTU, default 23), `error=0` once connected (after service discovery in ESPHome for type 5? **UNVERIFIED**; sending right after MTU exchange is expected). On failure: `connected=false`, `error=<code>`. On later link loss: send again with `connected=false` and the disconnect reason code; HA treats it as a drop.
- Disconnect (type 1): disconnect and send connection response `connected=false, error=0`. If the address is not connected, still reply `connected=false` (so the client's future resolves).
- Connect attempt timing: HA times out at ~ 30 s default; the device should abort the attempt at ~ 20 s and report an error.
- A connection is owned by the API client that opened it; when the API client disconnects, disconnect all its BLE links. GATT messages for an address not connected: reply `BluetoothGATTErrorResponse` with `error=-1` ("Not connected", custom ESPHome code) and handle = request handle (address-level request: handle 0).
- Pairing (type 2): reply `BluetoothDevicePairingResponse{paired, error}`. Unpair (3): `BluetoothDeviceUnpairingResponse{success, error}` (delete bond). Clear cache (6): `BluetoothDeviceClearCacheResponse{success, error}` (drop stored services).
- Read: success -> `BluetoothGATTReadResponse`; failure -> `BluetoothGATTErrorResponse`. Write with `response=true`: success -> `BluetoothGATTWriteResponse`, failure -> Error. Notify: `enable=true` -> write CCCD, then `BluetoothGATTNotifyResponse` (84); incoming notifications -> `BluetoothGATTNotifyDataResponse` (79); `enable=false` -> unsubscribe and also 84. Failure -> Error.
- Notification data length limited to MTU-3 (<=512).

### Error codes
`error` (int32) is the ESP-IDF Bluedroid `esp_gatt_status_t` number (as the client's table) or `-1` "Not connected" (ESPHome custom). Table (from `core.py`): 1 invalid handle, 2 read not permitted, 3 write not permitted, 4 invalid PDU, 5 insufficient authentication, 6 request not supported, 7 invalid offset, 8 insufficient authorization, 9 prepare queue full, 10 attribute not found, 11 attribute not long, 12 insufficient key size, 13 invalid attribute length, 14 unlikely error, 15 insufficient encryption, 16 unsupported group type, 17 insufficient resources, 128 application error, 129 internal error, 130 wrong state, 131 database full, 132 busy, 133 error, 134 command started, 135 illegal parameter, 136 pending, 137 auth fail, 138 more, 139 invalid configuration, 140 service started, 141 encrypted no mitm, 142 not encrypted, 143 congested, 144 duplicate registration, 145 already open, 146 cancel, 224 stack RSP, 225 app RSP, 239 unknown error, 253 CCC config error, 254 procedure already in progress, 255 out of range.
Mapping from NimBLE: ATT errors (`BLE_HS_ATT_ERR(x)`) -> same ATT error number for 1..17 (they coincide with the ATT spec codes); other NimBLE host errors -> 133 (generic error) or 129. Connect timeout -> 133; "already connected / no free slot" -> 132 busy (**mapping UNVERIFIED**, the choice is ours; clients just show the number).

### Slot selection by HA
Home Assistant (habluetooth + `bleak_esphome`) asks each proxy for its `BluetoothConnectionsFree` and the last advert RSSI of the target device; it picks the proxy with the best RSSI that has `free > 0` and reserves the slot locally. So: (a) report `free`/`limit` honestly, (b) the proxy must have seen the device advertising (HA picks by adverts), (c) report address_type from the adverts correctly, since HA copies it into the connect request. (Algorithm outline **UNVERIFIED**: not in the given sources, from general knowledge of HA.)

## 5. API versions vs features
| version | feature (relevant to proxy) |
|---------|------------------------------|
| 1.1 | basic entities (cover `is_closed` compat) |
| 1.7 | BluetoothServiceData `data` bytes (legacy_data removed) |
| 1.9 | `bluetooth_proxy_feature_flags` (field 15) replaces `legacy_bluetooth_proxy_version` (11) |
| 1.10 | `voice_assistant_feature_flags`; practical minimum for modern proxy (raw adverts, V3 connect, scanner state/mode) |
| 1.12 | `short_uuid` in GATT service/characteristic/descriptor |
| 1.14 | entity object_id optional (`MIN_VERSION_OBJECT_ID_OPTIONAL`), not BLE |
| 1.15 | `DeviceCapabilitiesRequest/Response` (149/150): clients read BLE flags + MAC from it |
| 1.16 | `MIN_VERSION_PROXY_ACK`: serial/IR proxy acks; not BLE |
| 1.18 | IR/RF transmit complete; USB serial port type; not BLE |
| 2.x | clients refuse major > 2 |
Removed: non-raw BluetoothLEAdvertisementResponse (id 67) in ESPHome 2025.8.0; password auth (ids 3/4) in 2026.1.0; `CONNECT` (type 0) V1 (use V3). `has_address_type` (field 3) is deprecated, scheduled for removal 2027.8, but current clients still send `true`.
Version numbers earlier than 1.10 and the mapping of 1.7/1.9/1.10/1.12 to features come from `model.py` compat code, `api.proto` comments and the `client.py` constants listed; 1.1, 1.7 entries are from code comments. Exact ESPHome release for each version is **UNVERIFIED**.

## 6. Checklist for the implementer
1. Frame: plaintext first (section 1.1) and test with `aioesphomeapi` client (`APIClient("host", 6053, None)`), then Noise.
2. Minimal message set to be seen by HA as a proxy: 1/2, 5/6, 7/8, 9/10, 11/19, 20, (28, 34, 38 ignore), 66, 93, 80/81, 126/127, then GATT 68-88.
3. Set flags 0x61 for observer-only; add 0x02|0x04|0x08|0x10 as connection/pairing/cache features land (0x7F total).
4. Always send DeviceInfo `name`, `mac_address`, `bluetooth_mac_address`, `esphome_version`.

## UNVERIFIED summary
Noise wire sizes of handshake messages (derived); docs' Noise data-frame example size field; mDNS TXT keys; log subscription semantics; keepalive numbers; batch size 16 and flush time; UUID split order; GATT property bit values; write-without-response / descriptor reply behaviour; connect response timing vs service discovery; scanner-state push trigger; HA slot selection algorithm; error mapping from NimBLE; minimum esphome_version HA accepts; single-subscriber rule; versions-to-ESPHome-release mapping.
