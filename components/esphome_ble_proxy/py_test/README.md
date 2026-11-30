# py_test - BLE proxy checks with aioesphomeapi

Setup once: `sh setup.sh` (venv `~/xzg_development/blproxy-venv`, Python >= 3.11; installs aioesphomeapi, habluetooth, bleak, bleak-esphome).

Run (from this dir): `PY=~/xzg_development/blproxy-venv/bin/python`
- `$PY check_basic.py HOST [--port 6053] [--key B64]` - device info, entities, ping. Exit 0/1.
- `$PY check_adverts.py HOST --seconds 10` - raw advert rate, unique MACs, bytes.
- `$PY check_gatt.py HOST AA:BB:.. [--addr-type 1] [--uuid U --read|--write HEX|--notify S]`
- `$PY check_slots.py HOST --seconds 15` - connection slots + scanner state.
- `$PY mock_server.py [--port 6053 --rate 50]` - plaintext fake device (no Noise, no GATT) to validate the client scripts before firmware exists.
