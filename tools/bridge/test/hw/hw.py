#!/usr/bin/env python3
"""One migration on a 4 MB ESP32 board with USB: old firmware -> bridge -> loader -> app, settings compared. ERASES THE BOARD.
usage: hw.py NAME --port /dev/cu.usbserial-X --ip A.B.C.D --legacy DIR/XZG_20240914 --bridge xzg_bridge.bin [--slot app0|app1]
             [--cut REGEX [--delay S] [--count N]] [--expect new|usb] [--max-min 12]
--legacy: path prefix of the old release files (.full.bin, .ota.bin). A fresh full image runs in app0, so the bridge lands in app1;
--slot app0 updates the old firmware once over the air first. --keep-nvs: as after a USB recovery
that left the settings and the journal of a failed migration in place. --cut: reset over EN (RTS) S seconds after REGEX in the UART log, like
a power cut. The bridge must be built with XZG_RELEASE_BASE of the test server (test/serve.py). Needs the IDF environment.
Log: /tmp/wp5/hw/NAME.log. Exit 0 = the expected result and all settings kept."""
import argparse, json, os, re, subprocess, sys, threading, time, urllib.parse, urllib.request
import serial

ap = argparse.ArgumentParser()
ap.add_argument("name")
for k in ("port", "ip", "legacy", "bridge"):
    ap.add_argument("--" + k, required=True)
ap.add_argument("--slot", choices=["app0", "app1"], default="app1")
ap.add_argument("--cut"); ap.add_argument("--delay", type=float, default=0); ap.add_argument("--count", type=int, default=1)
ap.add_argument("--expect", choices=["new", "usb"], default="new")
ap.add_argument("--keep-nvs", action="store_true", help="flash the old firmware without erasing NVS and journal")
ap.add_argument("--max-min", type=float, default=12)
a = ap.parse_args()
VER = re.search(r"(\d{8})$", a.legacy)[1]
W = "/tmp/wp5/hw"; os.makedirs(W, exist_ok=True)
T0 = time.time()
SET = {1: {"timeZoneName": "Europe/Kyiv", "ntpServ1": "ntp1.test.local", "ntpServ2": "ntp2.test.local"},
       3: {"baud": "115200", "port": "6639"},
       7: {"MqttEnable": "on", "MqttServer": "192.168.168.91", "MqttPort": "1884", "MqttUser": "miguser", "MqttPass": "migpass",
           "MqttTopic": "xzgbridge", "MqttInterval": "45", "mqttReconnect": "20"}}   # nothing listens on this port


def say(m):
    print("[%4.0f s] %s" % (time.time() - T0, m), flush=True)


def get(path, t=5, data=None):
    try:
        return urllib.request.urlopen("http://%s%s" % (a.ip, path), data=data, timeout=t).read().decode("latin1")
    except Exception:
        return ""


def wait(pred, secs, what):
    end = time.time() + secs
    while time.time() < end:
        if pred():
            return True
        time.sleep(3)
    say("TIMEOUT: " + what)
    return False


def old_up():
    return '"VERSION":"%s"' % VER in get("/api?action=1&param=root")


def upload(path):
    r = subprocess.run(["curl", "-s", "-m", "240", "-F", "file=@" + path, "http://%s/update" % a.ip, "-o", "/dev/null", "-w", "%{http_code}"],
                       capture_output=True, text=True)
    say("uploaded %s: HTTP %s" % (os.path.basename(path), r.stdout))


steps = [["erase-flash"], ["write-flash", "--flash-size", "keep", "0x0", a.legacy + ".full.bin"]]
if a.keep_nvs:
    d = open(a.legacy + ".full.bin", "rb").read()
    for f, b in (("lo", d[0x1000:0x9000]), ("hi", d[0xE000:0x3F0000])):
        open("%s/%s.bin" % (W, f), "wb").write(b)
    steps = [["write-flash", "--flash-size", "keep", "0x1000", W + "/lo.bin", "0xE000", W + "/hi.bin"]]
for cmd in steps:
    subprocess.run([sys.executable, "-m", "esptool", "--port", a.port, "--baud", "460800"] + cmd, check=True, stdout=subprocess.DEVNULL)
say("old firmware %s flashed" % VER)
if not wait(old_up, 150, "old firmware"):
    sys.exit(2)
if a.slot == "app0":
    upload(a.legacy + ".ota.bin"); time.sleep(15)
    if not wait(old_up, 150, "old firmware after its own update"):
        sys.exit(2)


def missing():
    """settings the old firmware does not show (it returns them in a response header)"""
    out = []
    for page, kv in SET.items():
        try:
            r = urllib.request.urlopen("http://%s/api?action=0&page=%d" % (a.ip, page), timeout=10).headers.get("respValuesArr") or "{}"
            have = [str(v) for v in json.loads(r).values()]
        except (OSError, ValueError):
            have = []
        out += [v for v in kv.values() if v not in ("on", "115200") and v not in have]
    return out


for _ in range(4):
    for page, kv in SET.items():
        get("/saveParams", 20, urllib.parse.urlencode({"pageId": page, **kv}).encode())
        time.sleep(5)
    if not missing():
        break
say("settings not taken by the old firmware: %s" % missing())
time.sleep(10)

ot = "%s/%s-otadata.bin" % (W, a.name)
subprocess.run([sys.executable, "-m", "esptool", "--port", a.port, "--baud", "115200", "read-flash", "0xE000", "0x2000", ot], check=True, stdout=subprocess.DEVNULL)
d = open(ot, "rb").read()
say("otadata of the old firmware (seq, state): " + str([(d[o:o + 4][::-1].hex(), d[o + 24:o + 28][::-1].hex()) for o in (0, 4096)]))
s = serial.Serial(); s.port = a.port; s.baudrate = 115200; s.timeout = 0.005; s.dtr = False; s.rts = False; s.open()
log = bytearray(); cuts = []; stop = False


def reader():
    pos, at = 0, None
    with open("%s/%s.log" % (W, a.name), "wb") as f:
        while not stop:
            d = s.read(max(1, s.in_waiting))
            if d:
                f.write(d); f.flush(); log.extend(d)
            if a.cut and at is None and len(cuts) < a.count:
                m = re.search(a.cut.encode(), bytes(log[pos:]))
                if m:
                    pos += m.end(); at = time.time() + a.delay
            if at and time.time() >= at:
                s.rts = True; time.sleep(0.25); s.rts = False
                at = None; cuts.append(time.time()); say("*** reset %d ***" % len(cuts))


threading.Thread(target=reader, daemon=True).start()
if not wait(old_up, 90, "old firmware after opening the port"):
    sys.exit(2)
time.sleep(5)
LOST = missing()
say("missing in the old firmware before the bridge: %s" % LOST)
upload(a.bridge)


def new_up():
    try:
        p = json.loads(get("/partinfo"))
        return any(x.get("running") for x in p["app"]) and any(x["label"] == "persist" for x in p["parts"])
    except (ValueError, KeyError, TypeError):
        return False


ok = wait(new_up, 90 if a.expect == "usb" else a.max_min * 60, "new firmware")
time.sleep(0 if a.expect == "usb" else 20)
stop = True; time.sleep(0.5); s.close()
txt = log.decode("latin1")
for l in txt.splitlines():
    if re.match(r"(bridge|fw|loader): ", l) and "POINT OF NO RETURN in" not in l:
        say(l[:170])
if a.cut and len(cuts) < a.count:
    say("FAIL: only %d of %d resets happened" % (len(cuts), a.count)); sys.exit(1)
if a.expect == "usb":
    say("result: " + ("new firmware is up" if ok else "does not start, last lines: " + " | ".join(txt.splitlines()[-4:])[:300]))
    sys.exit(0)
if not ok:
    say("FAIL"); sys.exit(1)
say("new firmware is up")
print(get("/partinfo")[:900])
flat = json.dumps(json.loads(get("/backup", 10) or "{}").get("cfg", {}))
bad = 0
for v in [v for kv in SET.values() for v in kv.values() if v not in ("on", "115200") and v not in LOST]:
    hit = '"%s"' % v in flat or re.search(r": %s\b" % re.escape(v), flat)
    bad += not hit
    if not hit:
        say("setting lost: " + v)
say("PASS" if not bad and not LOST else "FAIL: test settings were not in the old firmware" if not bad else "FAIL: %d settings" % bad)
sys.exit(bool(bad or LOST))
