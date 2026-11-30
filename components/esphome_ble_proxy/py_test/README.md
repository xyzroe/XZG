# py_test - BLE proxy checks with aioesphomeapi

Setup once: `sh setup.sh` (venv `~/xzg_development/blproxy-venv`, Python >= 3.11; installs aioesphomeapi, habluetooth, bleak, bleak-esphome).

Run (from this dir): `PY=~/xzg_development/blproxy-venv/bin/python`
- `$PY check_basic.py HOST [--port 6053] [--key B64]` - device info, entities, ping. Exit 0/1.
- `$PY check_adverts.py HOST --seconds 10` - raw advert rate, unique MACs, bytes.
- `$PY check_gatt.py HOST AA:BB:.. [--addr-type 1] [--uuid U --read|--write HEX|--notify S]`
- `$PY check_slots.py HOST --seconds 15` - connection slots + scanner state.
- `$PY mock_server.py [--port 6053 --rate 50]` - plaintext fake device (no Noise, no GATT) to validate the client scripts before firmware exists.
- GATT against the host server with the fake backend: `host_test$ make -f Makefile.server asan && ./server_main_asan --port 6071 --fake-gatt` (fake peripheral `AA:BB:CC:00:00:01`, failing connect `AA:BB:CC:00:00:02`; custom service chars `...def1` rw+notify (1 notification/s), `...def2` ro), then
  - `$PY check_gatt.py 127.0.0.1 --port 6071 AA:BB:CC:00:00:01 --uuid 12345678-1234-5678-1234-56789abcdef1 --write 4142 --response --read --notify 3.5 --min-notify 3`
  - `$PY check_gatt.py 127.0.0.1 --port 6071 AA:BB:CC:00:00:02 --expect-fail` (connect error 133) and `... AA:BB:CC:00:00:01 --owner-test` (other client gets error -1; slot freed when the owner drops)
  - `$PY check_bleak.py 127.0.0.1 --port 6071 --notify 3.5 --min-notify 3` - the Home Assistant stack: `bleak_esphome.connect_scanner` + habluetooth manager, then `bleak.BleakClient` connect/services/read/notify (no BlueZ needed; works on macOS).

- `check_entities.py`: entities (names, FNV-1 keys, units, state classes), subscribe_states, switch command. Needs the api_server entity hooks (`unhandled_msg`, `api_server_push_state`).
