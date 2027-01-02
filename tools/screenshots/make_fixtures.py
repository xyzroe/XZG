#!/usr/bin/env python3
"""Writes tools/screenshots/fixtures/*.json: SYNTHETIC data for the mock device (mock_device.mjs).

Every value here is invented. The JSON shapes follow the firmware (main/api*.c, main/zbota_api.c,
websrc/js/*.js); nothing is copied from a real board. Re-run after changing a value:
    python3 tools/screenshots/make_fixtures.py
Synthetic ranges (the --check of shoot.mjs allows only these):
    LAN 192.168.1.0/24, VPN 10.100.0.0/24, docs ranges 192.0.2.0/24 198.51.100.0/24 203.0.113.0/24,
    MACs AA:BB:CC:xx:xx:xx and 02:xx:xx:xx:xx:xx, IEEE aabbcc.... / 00124b000102....
"""
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "fixtures")
FW = "20261224 (1a2b3c4)"
IDF = "v6.1.1 (0a1b2c3)"
LOADER = "20261224 (1a2b3c4)"
MAC_ETH = "AA:BB:CC:00:00:0D"

root = {
    "hwRev": "ESP-Thread-BR-S3", "espModel": "ESP32-S3", "espCores": 2, "espFreq": 240,
    "espFlashSize": 8, "espPsram": 2, "espPsramPkg": 2, "espPsramType": 2, "espFlashType": 2,
    "ethEnbl": 1, "ethMac": MAC_ETH, "ethConn": 1, "ethSpd": 100, "ethDhcp": 1,
    "ethIp": "192.168.1.50", "ethMask": "255.255.255.0", "ethGate": "192.168.1.1",
    "ethDns1": "1.1.1.1", "ethDns2": "0.0.0.0", "ethIPv6": "fe80:0000:0000:0000:a8bb:ccff:fe00:000d",
    "wifiEnbl": 0, "wifiConn": 0, "wifiMac": "AA:BB:CC:00:00:0C",
    "apState": 0,
    "uptime": 273_845_000, "deviceTemp": "43.5", "espCpu": 12,
    "espHeapSize": 341, "espHeapUsed": 182, "espHeapMin": 121, "espHeapBlock": 96,
    "espPsramHeapSize": 2048, "espPsramHeapUsed": 64, "espPsramHeapMin": 1960, "espPsramHeapBlock": 1984,
    "espHeapAllSize": 2389, "espHeapAllUsed": 246, "espHeapAllMin": 2081,
    "espFsSize": 960, "espFsUsed": 540, "persistSize": 2048, "persistUsed": 72, "persistState": "ok",
    "espNvsSize": 630, "espNvsUsed": 142,
    "localTime": "Thu Dec 24 18:16:47 2026", "nightActive": 0,
    "connectedSocketStatus": 0, "flashMode": 0,
    "u1cln": 0, "u1time": 0, "u1tx": "0.0", "u1rx": "0.0", "connectedSocket": 0,
    "u1rstLvl": 1, "u1bslLvl": 1, "u1pinBusy": 0,
    "VERSION": FW, "ldrVersion": LOADER, "updAvail": False, "updLatest": "", "updState": "idle",
    "updProgress": 0, "fsStale": False, "deviceId": "XZG-1A2B", "idfVersion": IDF, "gccVersion": "15.2.0",
    "mqConnect": True, "mqBroker": "192.168.1.10", "mqConnectTime": 262_000, "mqPublished": 29, "mqReceived": 0,
    "wgEn": 1, "wgInit": 1, "wgConnect": 0, "wgDeviceAddr": "10.100.0.2", "wgRemoteAddr": "vpn.example.com",
    "zbOn": 1, "zbState": "up", "zbLine": "uart1", "zbAdapter": "ZBOSS", "zbCh": 11, "zbPan": "6a1e",
    "zbDev": 14, "zbJoin": 0, "zbRx": 48213, "zbTx": 30177,
    "bleOn": 1, "bleRole": 1, "bleCln": 1, "logOn": 1, "logBad": 0, "hwStatus": 1,
}

pages = {
    "1": {"deviceId": "XZG-1A2B", "ghMirror": "", "lang": "en", "disableLedUSB": False, "disableLedPwr": False, "timeZone": "Europe/Berlin",
          "nightMode": False, "startHour": "22:00", "endHour": "07:00", "updHour": "01:00", "updDays": "*",
          "autoIns": False, "updAutoCheck": False, "timeZoneName": "Europe/Berlin",
          "hwBtnIs": True, "hwLedUsbIs": False, "hwLedPwrIs": False, "hwLed3Is": False, "disableLed3": False,
          "ledRgb": 0, "ledTbl": "11090a1a2a080808080808", "ledTblDef": "11090a1a2a080808080808", "ledEvs": 2047, "accAuth": False, "accUser": "admin",
          "accPassSet": False, "accListEn": False, "accAllow": "", "accDeny": "", "accSvcWeb": True,
          "accSvcBridge": False, "accSvcBle": False},
    "2": {"wifiEnbl": False, "wifiSsid": "", "wifiPass": "", "wifiDhcp": True, "wifiIp": "0.0.0.0",
          "wifiMask": "255.255.255.0", "wifiGate": "0.0.0.0", "wifiDns1": "1.1.1.1", "wifiDns2": "8.8.8.8",
          "apMode": 0, "apSsid": "", "apPass": "", "apChannel": 1, "ethEnbl": True, "ethDhcp": True,
          "ethIp": "0.0.0.0", "ethMask": "255.255.255.0", "ethGate": "0.0.0.0", "ethDns1": "1.1.1.1",
          "ethDns2": "8.8.8.8", "ntpServ1": "pool.ntp.org", "ntpServ2": "time.google.com", "ntpDhcp": True,
          "disableWeb": False, "webAuth": False, "webUser": "", "webPass": "", "fwEnabled": False,
          "fwIp": "0.0.0.0", "fwMask": "255.255.255.0"},
    "3": {"uart1TcpPort": 6638, "uart2TcpPort": 6639, "uart1On": True, "uart2On": False, "uart1Role": 1,
          "uart2Role": 0, "uart1Baud": 115200, "uart2Baud": 115200, "uart1Mode": 0, "uart2Mode": 0, "zbAvail": 1},
    "7": {"mqttEnable": True, "mqttServer": "192.168.1.10", "mqttPort": 1883, "mqttUser": "mqtt-user",
          "mqttPass": "********", "mqttTopic": "XZG", "mqttUpdate": 60, "mqttDiscovery": True, "mqttHomed": True,
          "mqttHaPrefix": "homeassistant", "mqttHomedPrefix": "homed", "mqttReconnect": 15},
    "8": {"wgEnable": True, "wgLocalIP": "10.100.0.2", "wgLocalSubnet": "255.255.255.0", "wgLocalPort": 51820,
          "wgLocalGateway": "0.0.0.0", "wgLocalPrivKey": "********",
          "wgEndAddr": "vpn.example.com", "wgEndPubKey": "EXAMPLEpublicKEYexampleKEY0000000000000000=",
          "wgEndPort": 51820, "wgAllowedIP": "0.0.0.0", "wgAllowedMask": "0.0.0.0", "wgMakeDefault": False,
          "wgPreSharedKey": "", "wgKeepalive": 25},
    "9": {"boardName": "ESP-Thread-BR-S3", "boardVendor": "Espressif", "boardLogo": "", "boardCss": "",
          "hwStatus": 1, "ethPhy": "W5500", "ethAddr": 1, "ethClk": "0_IN", "ethMdc": -1, "ethMdio": -1,
          "ethPwr": 40, "ethHost": 2, "ethSclk": 21, "ethMosi": 45, "ethMiso": 38, "ethCs": 41, "ethInt": 39,
          "ethMhz": 36, "mistBtn": 0, "mistBtnPlr": 1, "mistLedPwr": -1, "mistLedPwrPlr": 1, "mistLedMode": -1,
          "mistLedModePlr": 1, "mistLed3": -1, "mistLed3Plr": 1, "mistLedRgb": 0, "mistUartSel": -1, "mistUartSelPlr": 1, "oneWire": -1, "tempOffset": 0,
          "1uartRx": 17, "1uartTx": 18, "1uartRts": -1, "1uartCts": -1, "1uartRst": 7, "1uartBsl": 8,
          "1uartRole": 1, "1uartRstPlr": 0, "1uartBslPlr": 0, "2uartRx": -1, "2uartTx": -1, "2uartRts": -1,
          "2uartCts": -1, "2uartRst": -1, "2uartBsl": -1, "2uartRole": 0, "2uartRstPlr": 0, "2uartBslPlr": 0,
          "hwCand": ["ESP-Thread-BR-S3"]},
    "10": {"logStdout": True, "logLevel": 3, "logUdpEn": False, "logUdpHost": "255.255.255.255", "logUdpPort": 6789,
           "logTcpEn": False, "logTcpHost": "", "logTcpPort": 8080, "logHttpEn": False,
           "logHttpUrl": "http://host:8000", "logMqttEn": False, "logMqttTopic": "", "logSseEn": True},
    "12": {"bleRole": 1, "bleParse": True, "bleAvail": 30, "blePubInt": 10, "bleKey": "", "bleMode": 0, "bleScanInt": 100, "bleScanWin": 50, "bleMaxConn": 2,
           "bleMaxCli": 2, "bleRssiMin": -95, "bleDedupMs": 1000, "bleRateMax": 50, "bleBatchMs": 100,
           "bleAllow": "", "bleDeny": ""},
}
pages["0"] = root
pages["5"] = root
pages["6"] = {}
pages["11"] = {}

ble_rssi = [-50, -53, -55, -58, -60, -61, -63, -65, -66, -68, -70, -71, -72, -74, -76, -78, -79, -81, -83, -85]
params = {
    "root": root,
    "chip": {"family": "ESP32-S3", "model": "ESP32-S3", "target": "esp32s3", "emac": False, "wifi": True,
             "uarts": 3, "temp": True,
             "gpios": list(range(0, 22)) + list(range(33, 49)), "inputOnly": []},
    "radioInfo": [
        {"uart": 1, "role": "zstack", "roleId": 1, "ok": True, "busy": False, "canBsl": True, "canReset": True,
         "uptime": 273_840_000, "local": True, "valid": True, "type": "znp", "model": "CC2652P7", "modelAge": 2600,
         "ieee": "AA:BB:CC:00:00:56:43:C3", "fw": "20260101", "proto": "2.1", "product": 1, "transport": 2,
         "stackType": 0, "build": -1, "board": "", "mfg": "", "bootloader": "", "bootOnly": False, "baud": 115200,
         "rtt": 3, "updated": 2600, "age": 2600, "fromBoot": True},
        {"uart": 2, "role": "raw", "roleId": 0, "ok": False, "reason": "raw", "busy": False, "canBsl": False,
         "canReset": False, "uptime": 273_840_000}],
    "ble": {"advRate": 13, "advDropped": 1874, "clients": 1, "connUsed": 0, "connMax": 2, "heapMin": 2_061_312,
           "heapFree": 2_172_416, "heapLargest": 2_031_616,
           "devices": [{"mac": "AA:BB:CC:00:00:%02X" % (0x10 + i), "name": ["", "LYWSD03MMC", "", "Flower care", ""][i % 5],
                        "rssi": r, "age": i % 4} for i, r in enumerate(ble_rssi)]},
    "pinState": [{"uart": 1, "busy": False, "rst": {"pin": 7, "level": 1, "active": 0, "forced": False},
                  "bsl": {"pin": 8, "level": 1, "active": 0, "forced": False}}, {"uart": 2, "busy": False}],
    "logStat": {"udp": {"on": False, "sent": 0, "drop": 0, "err": "", "conn": False},
                "tcp": {"on": False, "sent": 0, "drop": 0, "err": "", "conn": False},
                "http": {"on": False, "sent": 0, "drop": 0, "err": "", "conn": False},
                "mqtt": {"on": False, "sent": 0, "drop": 0, "err": "", "conn": False},
                "sse": {"on": True, "sent": 412, "drop": 0, "err": "", "clients": 1},
                "heapFree": 186_368, "psramFree": 2_031_616},
    "hw": pages["9"],
    "hwState": {"status": 1, "attention": False, "board": "ESP-Thread-BR-S3", "vendor": "Espressif", "logo": "", "css": ""},
    "update": {"state": "idle", "progress": 0, "available": False, "checked": 0, "current": FW, "latest": "",
               "tag": "", "url": "", "notes": "", "fsStale": False, "fsRev": "1a2b3c4", "fsCur": "1a2b3c4",
               "error": "", "auto": False, "repo": "xyzroe/XZG", "variant": "esp32s3-8mb"},
}

KB = 1024
parts = [("nvs", 1, 2, 0x9000, 20 * KB), ("otadata", 1, 0, 0xE000, 8 * KB), ("app0", 0, 16, 0x10000, 4224 * KB),
         ("loader", 0, 0, 0x430000, 768 * KB), ("persist", 1, 65, 0x4F0000, 2048 * KB),
         ("littlefs", 1, 131, 0x6F0000, 960 * KB), ("coredump", 1, 3, 0x7E0000, 112 * KB),
         ("certs", 1, 64, 0x7FC000, 16 * KB)]
partinfo = {
    "fw": FW, "idf": IDF, "gcc": "15.2.0", "chip": "ESP32-S3", "board": "ESP-Thread-BR-S3", "reset": "software",
    "coredump": {"present": False},
    "app": [{"label": "app0", "addr": "0x10000", "size": 4224 * KB, "running": True, "boot": True, "empty": False,
             "version": FW, "project": "XZG_esp-idf", "date": "Dec 24 2026", "time": "10:00:00", "idf": IDF,
             "state": "valid"}],
    "loader": {"label": "loader", "addr": "0x430000", "size": 768 * KB, "running": False, "boot": False,
               "empty": False, "version": LOADER, "project": "xzg_loader", "date": "Dec 24 2026", "time": "09:58:00",
               "idf": "v6.1.1", "state": "undefined", "proto": 2},
    "parts": [{"label": l, "type": t, "sub": s, "addr": hex(a), "size": z} for l, t, s, a, z in parts],
}

fs = {
    "/fs_data": [("css", 1, 0), ("html", 1, 0), ("img", 1, 0), ("json", 1, 0), ("js", 1, 0), ("x", 1, 0),
                 (".web_stamp", 0, 0), ("boards.json", 0, 5865), ("fsrev.txt", 0, 7)],
    "/fs_data/css": [("style.css.gz", 0, 31_244)],
    "/fs_data/html": [(n + ".html.gz", 0, s) for n, s in [("about", 1980), ("ble", 2410), ("debug", 2260),
                      ("general", 4120), ("hardware", 4390), ("loader", 2870), ("login", 1320), ("logs", 3540),
                      ("mqtt", 1890), ("mt", 610), ("network", 4980), ("root", 2140), ("tools", 3720),
                      ("uarts", 3060), ("vpn", 2650), ("zigbee", 5310)]],
    "/fs_data/js": [(n, 0, s) for n, s in [("functions.js.gz", 61_402), ("dash.js.gz", 14_870), ("zigbee.js.gz", 48_210),
                    ("jquery-min.js.gz", 30_590), ("bootstrap.bundle.min.js.gz", 23_410), ("i18next.min.js.gz", 13_930),
                    ("d3.min.js.gz", 92_150), ("masonry.js.gz", 7_220), ("zbimg.js.gz", 2_120)]],
    "/fs_data/json": [(c + ".json.gz", 0, 9_400 + 37 * i) for i, c in enumerate(["en", "de", "es", "fr", "it", "pl", "pt", "ru", "uk", "zh"])],
    "/fs_data/img": [("logo.svg", 0, 3_210), ("vendors", 1, 0)],
    "/fs_data/x": [],
}
fslist = {p: {"path": p, "total": 960 * KB, "used": 540 * KB, "heap": 186_368,
              "items": [{"n": n, "d": d, "s": s} for n, d, s in items]} for p, items in fs.items()}

secs = ["WPA2 PSK", "WPA WPA2 PSK", "WPA2 WPA3 PSK", "OPEN"]
enc = {"OPEN": 0, "WPA2 PSK": 3, "WPA WPA2 PSK": 4, "WPA2 WPA3 PSK": 7}
wifiscan = {"scanDone": True, "wifi": [{"ssid": "Neighbor WiFi %d" % (i + 1), "secure": enc[secs[i % 4]],
                                         "channel": [1, 6, 11, 3, 9, 1, 6, 11, 4, 8, 2, 10][i],
                                         "rssi": [-41, -47, -52, -55, -59, -63, -66, -70, -73, -76, -79, -82][i]}
                                        for i in range(12)]}

loglines = [
    "I (273801200) main: XZG 20261224 (1a2b3c4), board ESP-Thread-BR-S3",
    "I (273801210) eth: link up, 100 Mbps full duplex",
    "I (273801230) eth: got IP 192.168.1.50 mask 255.255.255.0 gw 192.168.1.1",
    "I (273801300) ntp: time synced from pool.ntp.org",
    "I (273801420) mqtt: connected to 192.168.1.10:1883 as XZG-1A2B",
    "I (273801480) zb: ZBOSS 20260101 on UART 1, channel 11, PAN 0x6a1e",
    "I (273801520) zb: network up, 14 devices",
    "D (273802010) zb: rx 0x3f21 genOnOff report status=on lqi 168",
    "I (273803110) ble_proxy: api client 192.168.1.20 connected",
    "D (273804500) ble_proxy: adv rate 13 /s, dropped 0",
    "W (273805120) zb: 0x9c44 'Front door' battery 18 %",
    "I (273806300) mqtt: published 12 states",
    "D (273807020) zb: rx 0xb7e3 msTemperatureMeasurement 21.4 C",
    "I (273808100) http: GET /api?action=1&param=root 200 (3 ms)",
    "D (273809250) ble_proxy: heap run 2172416/2061312/2031616",
    "I (273810480) zb: OTA image available for 'ZigUSB_C6' (0x00000198)",
]

with open(os.path.join(HERE, "..", "web", "mocks", "zigbee.json")) as f:
    zseed = json.load(f)
zseed["_comment"] = ("SYNTHETIC seed for tools/screenshots/mock_device.mjs (same shape as tools/web/mocks/zigbee.json, "
                     "addresses replaced by the synthetic ranges). Generated by make_fixtures.py.")
zseed["settings"].update({"zbPort": 1, "zbAdp1": 2, "zbAdapter": 2, "zbBaud": 0, "zbUrl": "",
                          "zbLibUrl": "https://raw.githubusercontent.com/xyzroe/xzg_zigbee_coordinator/ddb"})
zseed["status"].update({"adapter": "zboss", "fw": "20260101", "ieee": "aabbcc00005643c3", "panId": "6a1e",
                        "extPanId": "aabbccddeeff0011", "uptime": 273_840,
                        "lib": {"url": "https://raw.githubusercontent.com/xyzroe/xzg_zigbee_coordinator/ddb", "state": "ok", "cached": 34},
                        "transport": {"type": "uart", "rx": 48213, "tx": 30177, "connects": 1, "errors": 0}})
keep = ["Kitchen plug", "Washing machine", "Living room light", "Desk lamp", "Hallway switch", "Bedroom curtain",
        "Bathroom radiator", "Bedroom sensor", "Front door", "Stairs motion", "Cellar thermometer",
        "Garden relay", "Under the sink"]
devs = [d for d in zseed["devices"] if d["name"] in keep]
for i, d in enumerate(devs):
    d["ieee"] = "aabbcc%04x%06x" % (0xfffe, 0x100 + i)
    if d["name"] in ("Living room light", "Desk lamp"):
        d["groups"] = [{"id": 1, "ep": 1}]
newest = max(d["lastSeen"] for d in devs)
zigusb = {
    "ieee": "aabbccfffe00c6c6", "nwk": "d8b9", "name": "ZigUSB_C6", "manuf": "xyzroe", "model": "ZigUSB_C6",
    "fw": "407", "type": "router", "power": "dc", "powerSource": 4, "lqi": 137, "lastSeen": newest,
    "interview": "done", "lib": "missing", "active": True, "online": True, "manufCode": 0x3443,
    "ep": [{"ep": 1, "p": 260, "d": 2, "in": [0, 3, 6, 2820, 1026, 10, 1280], "out": [10, 25]},
           {"ep": 2, "p": 260, "d": 256, "in": [6], "out": []}, {"ep": 3, "p": 260, "d": 256, "in": [6], "out": []},
           {"ep": 4, "p": 260, "d": 2, "in": [6], "out": []}, {"ep": 242, "p": 41440, "d": 97, "in": [], "out": [33]}],
    "exposes": [{"name": "switch", "ep": 1, "key": "switch_1", "type": "switch", "access": "rw"},
                {"name": "voltage", "ep": 1, "key": "voltage", "type": "sensor", "unit": "V", "class": "voltage", "access": "r"},
                {"name": "current", "ep": 1, "key": "current", "type": "sensor", "unit": "A", "class": "current", "access": "r"},
                {"name": "power", "ep": 1, "key": "power", "type": "sensor", "unit": "W", "class": "power", "access": "r"},
                {"name": "temperature", "ep": 1, "key": "temperature", "type": "sensor", "unit": "°C", "class": "temperature", "access": "r"},
                {"name": "switch", "ep": 2, "key": "switch_2", "type": "switch", "access": "rw"},
                {"name": "switch", "ep": 3, "key": "switch_3", "type": "switch", "access": "rw"},
                {"name": "switch", "ep": 4, "key": "switch_4", "type": "switch", "access": "rw"}],
    "state": {"status_1": "on", "status_2": "off", "status_3": "off", "status_4": "off", "temperature": 36,
              "voltage": 5.12, "current": 0.42, "power": 2.15, "linkQuality": 137},
    "options": {"dcVoltageDivider": 100, "dcCurrentDivider": 100, "dcPowerDivider": 100},
    "warnings": [],
}
zseed["devices"] = [zigusb] + devs
zseed["status"]["devices"] = len(zseed["devices"])
zseed["joining"]["ieee"] = "aabbccfffe00feed"
zseed["groups"] = [{"id": 1, "name": "Living room", "state": {"status": "on", "level": 180}}]
zone = dict(zseed, devices=[zigusb], groups=[])
zone["status"] = dict(zseed["status"], devices=1)

deskl = next(d for d in devs if d["name"] == "Desk lamp")  # IKEA bulb: firmware update running (OTA progress ring + dialog)
zbota = {"ieee": deskl["ieee"], "state": "transfer", "pct": 42, "off": 188_416, "total": 448_000, "zcl": 0, "block_size": 48,
         "block_period_ms": 250, "bytes_per_s": 190, "eta_s": 1363,
         "dev": {"known": True, "manuf": 0x117C, "type": 0x2101, "ver": 0x24070631, "upg": 0},
         "file": {"present": True, "ver": 0x24070638, "size": 448_000}, "keep": None}

# profiles: overlays (deep merge) picked per shot with ?mock=<a,b> / the xzgmock cookie
profiles = {
    "olizig": {"_doc": "Zig-Star Olizig (ESP32, LAN8720 Ethernet, Z-Stack on UART 1)",
               "root": {"hwRev": "Olizig", "espModel": "ESP32-D0WD-V3", "espFlashSize": 4, "espPsram": 0,
                        "espPsramHeapSize": 0, "espFsSize": 704},
               "pages": {"9": {"boardName": "Olizig", "boardVendor": "Zig-Star", "boardLogo": "/img/vendors/zigstar.svg",
                               "boardCss": "/css/vendors/zigstar.css", "hwStatus": 4, "ethPhy": "LAN8720", "ethAddr": 0,
                               "ethClk": "17_OUT", "ethMdc": 23, "ethMdio": 18, "ethPwr": 12, "ethSclk": -1,
                               "ethMosi": -1, "ethMiso": -1, "ethCs": -1, "ethInt": -1, "ethMhz": 20, "mistBtn": 34,
                               "mistBtnPlr": 0, "tempOffset": 0, "1uartRx": 36, "1uartTx": 4, "1uartRst": 16,
                               "1uartBsl": 32, "1uartRole": 1, "hwCand": []}},
               "params": {"chip": {"family": "ESP32", "model": "ESP32-D0WD-V3", "target": "esp32", "emac": True, "uarts": 3,
                                   "gpios": [0, 1, 2, 3, 4, 5, 12, 13, 14, 15, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33, 34, 35, 36, 39],
                                   "inputOnly": [34, 35, 36, 39]},
                          "hwState": {"status": 4, "board": "Olizig", "vendor": "Zig-Star", "logo": "/img/vendors/zigstar.svg", "css": "/css/vendors/zigstar.css"}}},
    "leds": {"_doc": "board with LED 1 + LED 2, night mode on, pairing event ticked for LED 2",
             "root": {"ledPwrOn": 1, "ledModeOn": 0},
             "pages": {"1": {"hwLedUsbIs": True, "hwLedPwrIs": True, "nightMode": True, "startHour": "22:00", "endHour": "07:00",
                             "ledTbl": "11090a1a2a0808081a0808"},
                       "9": {"mistLedPwr": 14, "mistLedMode": 2}}},
    "led3": {"_doc": "three separate LEDs (LED 3 on a spare GPIO); the build has no VPN (ledEvs without bit 10)",
             "root": {"ledPwrOn": 1, "ledModeOn": 0, "led3On": 0},
             "pages": {"1": {"hwLedUsbIs": True, "hwLedPwrIs": True, "hwLed3Is": True, "ledEvs": 1023},
                       "9": {"mistLedPwr": 14, "mistLedMode": 2, "mistLed3": 4}}},
    "rgb": {"_doc": "one RGB LED on three GPIOs (green LED 1, blue LED 2, red LED 3), RGB defaults",
            "root": {"ledPwrOn": 1, "ledModeOn": 0, "led3On": 0, "ledRgb": 1},
            "pages": {"1": {"hwLedUsbIs": True, "hwLedPwrIs": True, "hwLed3Is": True, "ledRgb": 1,
                            "ledTbl": "11090a1d2c2e1c1a1b0808", "ledTblDef": "11090a1d2c2e1c1a1b0808"},
                      "9": {"mistLedPwr": 14, "mistLedMode": 2, "mistLed3": 4, "mistLedRgb": 1}}},
    "acl": {"_doc": "example IP access lists (General page)",
            "pages": {"1": {"accAllow": "192.168.1.0/24, 10.0.0.5", "accDeny": "203.0.113.7"}}},
    "wifi": {"_doc": "Wi-Fi enabled (scan results come from /api?action=3)", "pages": {"2": {"wifiEnbl": True}},
             "root": {"wifiEnbl": 1, "wifiConn": 2}},
    "serial": {"_doc": "UART 1 as a network serial bridge (no local Zigbee coordinator)",
               "root": {"zbOn": 0}, "zigbee": "off", "pages": {"3": {"uart1Mode": 0}},
               "radioInfo": [dict(params["radioInfo"][0], local=False), params["radioInfo"][1]]},
    "statusbar": {"_doc": "header icons Ethernet, Wi-Fi, remote logs with a warning",
                  "root": {"wifiEnbl": 1, "wifiConn": 2, "logOn": 2, "logBad": 1, "mqBroker": "-", "bleOn": 0, "zbOn": 0, "wgEn": 0, "u1cln": None}},
    "allicons": {"_doc": "every header icon active",
                 "root": {"wifiEnbl": 1, "wifiConn": 1, "wifiSsid": "HomeNet", "wifiIp": "192.168.1.51", "wifiRssi": -52,
                          "wgEn": 1, "wgConnect": 1, "updAvail": True, "updLatest": "20261231", "u1cln": 1}},
    "update": {"_doc": "a newer release is available",
               "root": {"updAvail": True, "updLatest": "20261231"},
               "params": {"update": {"available": True, "latest": "20261231 (5d6e7f8)", "tag": "20261231", "checked": 1798110000}}},
    "coredump": {"_doc": "a stored crash dump",
                 "partinfo": {"coredump": {"present": True, "size": 65536,
                                           "summary": {"task": "zb_task", "pc": "0x420a1b2c", "exc": "LoadProhibited", "ver": FW}}}},
    "selftest-leak": {"_doc": "NOT for shots: non-synthetic values that shoot.mjs --check must reject",
                      "root": {"ethIp": "172.16.5.9", "ethMac": "F0:12:34:56:78:9A"}},
    "zigbee-one": {"_doc": "Zigbee network with only ZigUSB_C6", "zigbee": "one", "root": {"zbDev": 1}},
}

os.makedirs(OUT, exist_ok=True)
# rules of the Automations page (xzg_automation_component/SCHEMA.md), seeded into tools/web/mocks/automation.mjs
automations = {'v': 1, 'rules': [{'id': 1, 'name': 'Stairs night light', 'on': True, 'mode': 'restart', 'when': [{'t': 'zb', 'dev': '0xaabbccfffe00010a', 'key': 'occupancy', 'eq': True}], 'if': [{'c': 'time', 'from': 'sunset', 'to': '23:30'}], 'do': [{'a': 'zb', 'dev': '0xaabbccfffe000102', 'set': {'status': 'ON'}}, {'a': 'wait', 's': 120}, {'a': 'zb', 'dev': '0xaabbccfffe000102', 'set': {'status': 'OFF'}}]}, {'id': 2, 'name': 'Button toggles lamp', 'on': True, 'mode': 'single', 'when': [{'t': 'zb_action', 'dev': '0xaabbccfffe000104', 'eq': 'single'}], 'do': [{'a': 'zb', 'dev': '0xaabbccfffe000103', 'set': {'status': 'TOGGLE'}}]}, {'id': 3, 'name': 'Water leak', 'on': True, 'mode': 'queued', 'when': [{'t': 'zb', 'dev': '0xaabbccfffe00010b', 'key': 'waterLeak', 'eq': True}], 'do': [{'a': 'zb', 'dev': '0xaabbccfffe000101', 'set': {'status': 'OFF'}}, {'a': 'log', 'text': 'Leak under the sink'}]}, {'id': 4, 'name': 'Morning heating', 'on': False, 'mode': 'restart', 'when': [{'t': 'time', 'at': '06:30', 'days': 31}], 'do': [{'a': 'zb', 'dev': '0xaabbccfffe000107', 'set': {'targetTemperature': 21}}]}]}

files = {"device.json": {"_comment": "SYNTHETIC mock device data, generated by make_fixtures.py - do not edit by hand",
                         "pages": pages, "params": params, "partinfo": partinfo, "fs": fslist, "wifiScan": wifiscan,
                         "logLines": loglines, "zbota": zbota},
         "profiles.json": profiles, "automations.json": automations, "zigbee.json": zseed, "zigbee-one.json": zone}
for name, obj in files.items():
    with open(os.path.join(OUT, name), "w") as f:
        json.dump(obj, f, indent=1, ensure_ascii=False)
        f.write("\n")
print("wrote", ", ".join(files))
