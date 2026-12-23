#!/usr/bin/env python3
"""One migration from an older IDF table on a board with USB. KEEPS NVS (board profile), erases the rest.
usage: hw_idf.py NAME --port /dev/cu.usbserial-X --ip A.B.C.D --old BUILD_DIR --bridge xzg_bridge.bin [--oldslot app0|app1]
                 [--cut REGEX [--delay S] [--count N]] [--expect new|old|usb] [--usb-bridge] [--mb 16|8|4]
--old: build directory of the old firmware (flasher_args.json). The bridge goes through POST /update of the old firmware, or with --usb-bridge
into app0 over USB (table with one slot). --oldslot app1: the old firmware updates itself first, so the bridge lands in app0.
--cut: reset over EN (RTS) S seconds after REGEX in the UART log. The bridge must be built with XZG_RELEASE_BASE of the test server
(test/serve.py). Needs the IDF environment. Log: /tmp/brcur/hw/NAME.log. Exit 0 = expected result, settings unchanged."""
import argparse, json, os, re, subprocess, sys, threading, time, urllib.request, serial
ap = argparse.ArgumentParser(); ap.add_argument("name")
ap.add_argument("--port", required=True); ap.add_argument("--ip", required=True)
ap.add_argument("--old", required=True); ap.add_argument("--bridge", required=True)
ap.add_argument("--oldslot", default="app0"); ap.add_argument("--cut"); ap.add_argument("--delay", type=float, default=0); ap.add_argument("--count", type=int, default=1)
ap.add_argument("--expect", default="new"); ap.add_argument("--usb-bridge", action="store_true"); ap.add_argument("--mb", type=int, default=16)
ap.add_argument("--max-min", type=float, default=10)
a = ap.parse_args()
W = "/tmp/brcur/hw"; os.makedirs(W, exist_ok=True); T0 = time.time()
def say(m): print("[%4.0f s] %s" % (time.time() - T0, m), flush=True)
def get(p, t=5, data=None):
    try: return urllib.request.urlopen("http://%s%s" % (a.ip, p), data=data, timeout=t).read().decode("latin1")
    except Exception: return ""
def js(p, t=8):
    try: return json.loads(get(p, t))
    except ValueError: return {}
def wait(f, secs, what):
    end = time.time() + secs
    while time.time() < end:
        if f(): return True
        time.sleep(1.5)
    say("TIMEOUT " + what); return False
def esp(*c): subprocess.run([sys.executable, "-m", "esptool", "--port", a.port, "--baud", "460800", *c], check=True, stdout=subprocess.DEVNULL)
fa = json.load(open(a.old + "/flasher_args.json"))["flash_files"]
top = {16: 0x1000000, 8: 0x800000, 4: 0x400000}[a.mb]
if a.mb == 16: esp("erase-region", "0xCB0000", hex(top - 0xCB0000))
if a.mb == 4: esp("erase-region", "0x230000", "0xC0000")
esp("erase-region", "0x7E0000" if a.mb > 4 else "0x3E0000", "0x20000")
files = sum(([k, os.path.join(a.old, v)] for k, v in fa.items()), [])
if a.usb_bridge: files[files.index("0x10000") + 1] = a.bridge
esp("write-flash", "--flash-size", "keep", *files)
say("old firmware flashed: " + " ".join(fa))
s = serial.Serial(); s.port = a.port; s.baudrate = 115200; s.timeout = 0.005; s.dtr = False; s.rts = False; s.open()
log = bytearray(); cuts = []; stop = False
def reader():
    pos, at = 0, None
    with open("%s/%s.log" % (W, a.name), "wb") as f:
        while not stop:
            d = s.read(max(1, s.in_waiting))
            if d: f.write(d); f.flush(); log.extend(d)
            if a.cut and at is None and len(cuts) < a.count:
                m = re.search(a.cut.encode(), bytes(log[pos:]))
                if m: pos += m.end(); at = time.time() + a.delay
            if at and time.time() >= at:
                s.rts = True; time.sleep(0.25); s.rts = False; at = None; cuts.append(1); say("*** reset %d ***" % len(cuts))
threading.Thread(target=reader, daemon=True).start()
def old_up():
    p = js("/partinfo"); r = [x for x in p.get("app", []) if x.get("running")]
    return bool(r) and "loader" not in p and r[0]["label"]
cfg = {}
if not a.usb_bridge:
    s.rts = True; time.sleep(0.2); s.rts = False
    if not wait(old_up, 120, "old firmware"): sys.exit(2)
    def up(path):
        r = subprocess.run(["curl", "-s", "-m", "240", "-H", "Content-Type: application/octet-stream", "-H", "Expect:", "--data-binary", "@" + path,
                            "http://%s/update" % a.ip, "-w", " HTTP %{http_code}"], capture_output=True, text=True)
        say("upload %s: %s" % (os.path.basename(path), r.stdout[-80:]))
    if a.oldslot == "app1":
        up(a.old + "/XZG_esp-idf.bin"); time.sleep(8)
        if not wait(lambda: old_up() == "app1", 90, "old in app1"): sys.exit(2)
    say("old firmware runs in " + str(old_up())); cfg = js("/backup").get("cfg", {}); say("cfg sections: %s" % list(cfg))
    time.sleep(3); up(a.bridge)
def new_up():
    p = js("/partinfo")
    return "loader" in p and any(x.get("running") and x["label"] == "app0" for x in p.get("app", []))
def done(): return new_up() if a.expect != "old" else (b"selecting the old firmware" in log or len(cuts) >= a.count > 0 and a.cut) and old_up()
t1 = time.time(); ok = wait(done, 125 if a.expect == "usb" else a.max_min * 60, a.expect)
say("%s after %.0f s from the upload" % ("up" if ok else "NOT up", time.time() - t1))
if a.expect != "usb": time.sleep(20)
stop = True; time.sleep(0.3); s.close()
for l in log.decode("latin1").splitlines():
    if re.match(r"(bridge|fw|loader): |rst:|Guru|abort", l) and "RETURN in" not in l: say(l[:190])
bad = []
if a.cut and len(cuts) < a.count: bad.append("only %d resets" % len(cuts))
if a.expect == "usb": say("result: " + ("up" if ok else "dead")); sys.exit(0)
if not ok: bad.append("not up")
p, r, c2 = js("/partinfo"), js("/api?action=1&param=root"), js("/backup").get("cfg", {})
say("parts: %s" % json.dumps({k: v for k, v in p.items() if k in ("fw", "loader", "app", "parts")})[:1500])
say("root: %s" % {k: r.get(k) for k in ("VERSION", "ldrVersion", "hwRev", "ethIp", "espFlashSize", "espPsram", "persistState", "persistSize", "zbState", "zbAdapter", "zbCh", "zbPan", "mqBroker", "fsStale")})
if a.expect == "new" and r.get("persistState") != "ok": bad.append("persist")
if cfg:
    diff = [k + "." + kk for k in cfg if isinstance(cfg[k], dict) for kk in cfg[k] if kk not in (c2.get(k) or {}) or cfg[k][kk] != c2[k][kk]]
    say("settings that differ: %s" % diff)
    if diff: bad.append("settings")
say("PASS" if not bad else "FAIL: " + ", ".join(bad)); sys.exit(bool(bad))
