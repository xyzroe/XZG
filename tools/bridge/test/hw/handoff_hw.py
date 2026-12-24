#!/usr/bin/env python3
"""App -> loader handoff on real hardware: only on request, for one start, a firmware flashed over USB is started.
Keeps the settings (NVS) and `persist`. Needs the IDF environment (esptool), USB and the board in this LAN.

  handoff_hw.py --port /dev/cu.X --chip esp32 --mb 4 --ip 192.168.1.5 --build build-esp32-4mb \
      --loader tools/bridge/build-loader-esp32/xzg_loader.bin --other <XZG_esp-idf.bin of another build> [--repro]

--repro: only show what the installed firmware does (POST without confirmation, then a USB flash of app0), changes no loader.
"""
import argparse, http.client, json, os, re, subprocess, sys, time, urllib.error, urllib.request
import serial

ap = argparse.ArgumentParser()
for a in "port chip ip build loader other".split():
    ap.add_argument("--" + a, required=True)
ap.add_argument("--mb", type=int, required=True)
ap.add_argument("--repro", action="store_true")
A = ap.parse_args()
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../..")
OFF = {r[0]: r[3] for r in (re.split(r",\s*", x.strip()) for x in open(f"{R}/partitions_{A.mb}mb.csv") if x[0] not in "#\n")}
APP, FS = A.build + "/XZG_esp-idf.bin", A.build + "/littlefs.bin"
YES = {"X-Confirm": "loader"}


def esptool(*a):
    r = subprocess.run([sys.executable, "-m", "esptool", "--chip", A.chip, "-p", A.port, "-b", "460800", *a], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("esptool failed: " + (r.stdout + r.stderr)[-600:])


def flash(*pairs):
    esptool("write-flash", *pairs)


def req(path, body=None, h={}, t=4):
    try:
        with urllib.request.urlopen(urllib.request.Request(f"http://{A.ip}{path}", body, h), timeout=t) as r:
            return r.status, r.read().decode(errors="replace")
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode(errors="replace")
    except (OSError, http.client.HTTPException) as e:
        return 0, str(e)


def js(path):
    c, b = req(path)
    return json.loads(b) if c == 200 and b.startswith("{") else None


def who():
    """('app', result of the loader + fw) or ('loader', its status) or None"""
    s = js("/status")
    if s and "proto" in s:
        return "loader", s
    s, p = js("/api/loader/status"), js("/partinfo")
    return ("app", {**s, "fw": p["fw"]}) if s and p else None


def expect(want, what, t=90):
    """the first one that answers must be the right one, and it stays"""
    t0 = time.time()
    while not (w := who()):
        if time.time() - t0 > t:
            raise SystemExit("FAILED: nobody answers: " + what)
        time.sleep(0.5)
    dt = time.time() - t0
    time.sleep(6)
    w2 = who()
    d = w[1]
    print("   %s after %.0f s: %s" % (w[0], dt, {k: d[k] for k in ("fw", "phase", "op", "auth", "msg") if k in d}))
    check(w[0] == want and w2 and w2[0] == want, what)
    return d


def check(ok, what):
    print("   %s %s" % ("ok  " if ok else "FAIL", what), flush=True)
    if not ok:
        raise SystemExit("FAILED: " + what)


def to_loader():
    c, b = req("/app/boot?label=loader", b"", YES)
    check(c == 200, "confirmed request accepted")
    time.sleep(3)
    s = expect("loader", "loader runs")
    check(s["op"] == 2 and s["auth"] == 1, "waits for an upload, token needed")
    return json.loads(b)["tok"]


def decision(t=12):
    """line the loader prints at its start"""
    t0, b = time.time(), b""
    while time.time() - t0 < t and not re.search(rb"loader: op .*\n", b):
        try:   # the native USB port of the S3 disappears during a reset
            with serial.Serial(A.port, 115200, timeout=0.5) as p:
                p.dtr = False
                p.rts = True
                time.sleep(0.1)
                p.rts = False
                t1 = time.time()
                while time.time() - t1 < 6 and not re.search(rb"loader: op .*\n", b):
                    b += p.read(4096)
        except OSError:
            time.sleep(0.3)
    m = re.search(rb"loader: op .*", b)
    print("   serial:", m.group().decode().strip() if m else "(no line)")


print("== before", flush=True)
expect("app", "app runs")
if A.repro:
    c, b = req("/app/boot?label=loader", b"")
    print("   POST without confirmation:", c)
    time.sleep(3)
    print("  ", who())
    flash(OFF["app0"], APP)
    time.sleep(3)
    t0 = time.time()
    while not (w := who()) and time.time() - t0 < 90:
        time.sleep(0.5)
    print("   after the USB flash of app0:", w)
    print("   POST /boot:", req("/boot", b"", {"X-Ldr-Token": json.loads(b).get("tok", "")} if c == 200 else {}))
    sys.exit()

print("== USB: app, web files, loader; otadata blank, as `idf.py flash` does", flush=True)
flash(OFF["otadata"], A.build + "/ota_data_initial.bin", OFF["app0"], APP, OFF["littlefs"], FS, OFF["loader"], A.loader)
NEW = expect("app", "app runs")["fw"]

print("== requests that must do nothing", flush=True)
me = "http://" + A.ip
for name, body, h in (("POST without confirmation", b"", {}), ("GET", None, YES), ("wrong value", b"", {"X-Confirm": "1"}),
                      ("own page, no confirmation", b"", {"Origin": me}), ("foreign page", b"", {**YES, "Origin": "http://evil.example"}),
                      ("Origin null", b"", {**YES, "Origin": "null"}), ("very long Origin", b"", {**YES, "Origin": me + "x" * 200})):
    c, b = req("/app/boot?label=loader", body, h)
    # a GET gets the web page like every unknown path
    check(c == 403 or (body is None and '"tok"' not in b), "%s: %d %s" % (name, c, b[:70] if c == 403 else ""))
expect("app", "still the app, no restart")

print("== the page's request; reset while the loader waits", flush=True)
c, b = req("/app/boot?label=loader", b"", {**YES, "Origin": me})
check(c == 200, "accepted with the Origin of the device")
time.sleep(3)
expect("loader", "loader runs")
decision()
d = expect("app", "back in the app")
check(d["phase"] == "failed" and d["op"] == 2, "the app knows why")

print("== USB flash of app0 only while the loader waits: another build", flush=True)
to_loader()
flash(OFF["app0"], A.other)
d = expect("app", "the flashed app runs")
check(d["fw"] != NEW, "it is the other build")

print("== the same without a reset by the loader before: serial line; back to the new build", flush=True)
to_loader()
esptool("--after", "no-reset", "write-flash", OFF["app0"], APP)
decision()
check(expect("app", "the flashed app runs")["fw"] == NEW, "it is the new build")

print("== the same build again", flush=True)
to_loader()
flash(OFF["app0"], APP)
expect("app", "the flashed app runs")

print("== USB flash of app0 only while the app runs", flush=True)
flash(OFF["app0"], APP)
expect("app", "the flashed app runs")

print("== upload cut half way, reset: no valid app, the loader goes on waiting", flush=True)
tok = to_loader()
img = open(APP, "rb").read()
k = http.client.HTTPConnection(A.ip, timeout=30)
k.putrequest("POST", "/upload")
k.putheader("Content-Length", str(len(img)))
k.putheader("X-Ldr-Token", tok)
k.endheaders()
k.send(img[:len(img) // 2])
k.close()
time.sleep(25)
decision()
s = expect("loader", "loader runs")
check(s["op"] == 2 and s["app"] == 0, "still waiting, no app")
c, b = req("/upload", img, {"X-Ldr-Token": tok}, 120)
check(c == 200, "upload: " + b)
time.sleep(3)
check(expect("app", "app runs")["phase"] == "ok", "result ok")
decision()
expect("app", "a reset starts the app")
print("== PASS")
