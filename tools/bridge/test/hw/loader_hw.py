#!/usr/bin/env python3
"""Loader on real hardware. Needs the IDF environment (esptool), USB and the board in this LAN. ERASES the board's settings:
NVS is generated here from websrc/boards/boards.json, nothing is read back from the board.

  loader_hw.py --port /dev/cu.usbmodemX --chip esp32s3 --board ESP-Thread-BR-S3 --ip 192.168.168.80 --host <this Mac> \
      --boot bootloader.bin --table partition-table.bin --app XZG_esp-idf.bin --fs littlefs.bin --loader xzg_loader.bin \
      --certs certs.bin [--ssid S --psk P] [--crash crash_app.bin] test [test ...]
"""
import argparse, hashlib, http.server, json, os, random, subprocess, sys, tempfile, threading, time, urllib.error, urllib.request

R = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../..")
ap = argparse.ArgumentParser()
for a in "port chip board ip host boot table app fs loader certs".split():
    ap.add_argument("--" + a, required=True)
for a in "ssid psk crash https".split():
    ap.add_argument("--" + a)
ap.add_argument("--srv", type=int, default=8124)
ap.add_argument("tests", nargs="+")
A = ap.parse_args()
sys.path.insert(0, os.path.join(os.environ["IDF_PATH"], "components/partition_table"))
import gen_esp32part  # noqa: E402

T = {p.name: p for p in gen_esp32part.PartitionTable.from_binary(open(A.table, "rb").read())}
TMP = tempfile.mkdtemp(prefix="wp2hw")
APP, FS = open(A.app, "rb").read(), open(A.fs, "rb").read()
CRASH = open(A.crash, "rb").read() if A.crash else b""
MB = {0x220000: 4, 0x5A0000: 8, 0xCA0000: 16}[T["app0"].size]
random.seed(7)
PERSIST = random.randbytes(T["persist"].size)   # stands for user data; must be the same bytes after every test
sha = lambda b: hashlib.sha256(b).hexdigest()  # noqa: E731


def tmp(name, data):
    p = os.path.join(TMP, name)
    open(p, "wb").write(data)
    return p


# ---- release server with faults
FILES, FAULT, HITS = {}, {}, []


class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        HITS.append(self.path)
        f, b = FAULT.get(self.path, ""), FILES.get(self.path)
        if b is None or f == "404":
            return self.send_error(404)
        if f == "flip":
            b = b[:300000] + bytes([b[300000] ^ 1]) + b[300001:]
        self.send_response(200)
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        try:
            if f == "cut":
                b = b[:len(b) // 2]
            for i in range(0, len(b), 16384):
                self.wfile.write(b[i:i + 16384])
                if f == "slow":
                    time.sleep(0.15)
        except OSError:
            pass

    def log_message(self, *a):
        pass


threading.Thread(target=http.server.ThreadingHTTPServer(("0.0.0.0", A.srv), H).serve_forever, daemon=True).start()
U = "http://%s:%d" % (A.host, A.srv)


def release(tag, app, fs, manifest=True):
    FILES.update({f"/download/{tag}/app.bin": app, f"/download/{tag}/fs.bin": fs})
    if manifest:
        FILES[f"/download/{tag}/manifest.json"] = json.dumps({"schema": 2, "tag": tag, "variants": {f"{A.chip}-{MB}mb": {
            k: {"file": k + ".bin", "size": len(v), "sha256": sha(v)} for k, v in (("app", app), ("fs", fs))}}}).encode()


# ---- board
def esptool(*a, after="hard-reset"):
    c = [sys.executable, "-m", "esptool", "--chip", A.chip, "-p", A.port, "-b", "460800", "--after", after, *map(str, a)]
    r = subprocess.run(c, capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("esptool failed: " + (r.stdout + r.stderr)[-600:])
    return r.stdout


def nvs(ldr={}, net={}):
    b = json.load(open(R + "/websrc/boards/boards.json"))
    b = next(x for x in (b["boards"] if isinstance(b, dict) else b) if x["name"] == A.board)
    b["status"] = 4
    rows = ["key,type,encoding,value", "storage,namespace,,",
            "hw-config,file,binary," + tmp("hw.json", json.dumps(b).encode() + b"\0"),
            "network-config,file,binary," + tmp("net.json", json.dumps({"ethEnbl": True, "ethDhcp": True, "wifiEnbl": False, **net}).encode() + b"\0"),
            "ldr,namespace,,"]
    enc = {int: "u32", str: "string", bytes: "hex2bin"}
    for k, v in ldr.items():
        u8 = k in ("ver", "op", "state", "tries", "done", "abrt", "auto")
        rows.append(f"{k},data,{'u8' if u8 else enc[type(v)]},{v.hex() if isinstance(v, bytes) else v}")
    csv, out = tmp("nvs.csv", "\n".join(rows).encode() + b"\n"), os.path.join(TMP, "nvs.bin")
    subprocess.run([sys.executable, os.environ["IDF_PATH"] + "/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py",
                    "generate", csv, out, hex(T["nvs"].size)], check=True, capture_output=True)
    return out


def flash(app=b"", fs=b"", ldr={}, net={}, otadata=b"\xff" * 0x2000):
    """complete board; app/fs b"" = erased"""
    blank = lambda n, d: tmp(n + ".img", d or b"\xff" * T[n].size)  # noqa: E731
    HITS.clear()
    FAULT.clear()
    esptool("write-flash", "0x1000" if A.chip == "esp32" else "0x0", A.boot, "0x8000", A.table,
            hex(T["nvs"].offset), nvs(ldr, net), hex(T["otadata"].offset), tmp("ota.img", otadata), hex(T["loader"].offset), A.loader,
            hex(T["certs"].offset), A.certs, hex(T["persist"].offset), tmp("persist.img", PERSIST),
            hex(T["app0"].offset), blank("app0", app), hex(T["littlefs"].offset), blank("littlefs", fs))


def req(path, body=None, tok=None, t=8, h={}):
    h = {**h, **({"X-Ldr-Token": tok} if tok else {})}
    try:
        with urllib.request.urlopen(urllib.request.Request(f"http://{A.ip}{path}", body, h), timeout=t) as r:
            return r.status, r.read().decode(errors="replace")
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode(errors="replace")
    except OSError as e:
        return 0, str(e)


def status():
    c, b = req("/status", t=3)
    try:
        return json.loads(b) if c == 200 else {}
    except ValueError:
        return {}


def wait(what, fn, t=120):
    t0, last = time.time(), None
    while time.time() - t0 < t:
        s = status()
        if s and s.get("msg") != last:
            last = s.get("msg")
            print("   %5.1f s  %s | ph=%s app=%s fs=%s op=%s" % (time.time() - t0, last, s["ph"], s["app"], s["fs"], s.get("op")))
        r = fn(s)
        if r:
            print("   %5.1f s  %s" % (time.time() - t0, what))
            return r
        time.sleep(0.4)
    raise SystemExit("TIMEOUT: " + what)


def app_up(t=150):
    """the app answers; returns its report about the loader"""
    def f(s):
        c, b = req("/api/loader/status", t=3)
        return json.loads(b) if c == 200 and b.startswith("{") else None
    r = wait("app runs", f, t)
    print("   app says:", r)
    return r


def loader_up(t=90):
    return wait("loader page", lambda s: s if s.get("proto") == 2 else None, t)


def same(**parts):
    """compares flash with the expected bytes, always including persist"""
    parts["persist"] = PERSIST
    esptool("verify-flash", *sum(([hex(T[n].offset), tmp(n + ".want", d)] for n, d in parts.items()), []))
    print("   flash verified:", ", ".join(parts))


def cmd(op, tag="", url="app.bin", **k):
    d = {"ver": 2, "op": op, "seq": 77, "state": 0}
    if op in (1, 3, 6):
        app = op != 3
        d.update(url=url if url.startswith("https") else f"{U}/download/{tag}/{url if app else 'fs.bin'}", size=len(APP if app else FS), sha=bytes.fromhex(sha(APP if app else FS)))
    if op == 6:
        d.update(fsurl=f"{U}/download/{tag}/fs.bin", fssize=len(FS), fssha=bytes.fromhex(sha(FS)))
    return {**d, **k}


last = lambda tag, app: {"last_url": f"{U}/download/{tag}/app.bin", "last_size": len(app), "last_sha": bytes.fromhex(sha(app))}  # noqa: E731


def check(ok, what):
    print("   %s %s" % ("ok  " if ok else "FAIL", what))
    if not ok:
        raise SystemExit("FAILED: " + what)


# ---- tests
def t_upload():
    """empty board: page, wrong files, web FS and app by upload"""
    flash()
    s = loader_up()
    print("   ", s)
    check(s["variant"] == f"{A.chip}-{MB}mb" and s["auth"] == 0 and s["fs"] == "missing" and s["app"] == 0 and s["certs"] > 0, "status fields")
    check(req("/upload?t=fs", FS[:-4096], t=60)[0] == 500, "web FS of another size refused")
    check(req("/upload", FS, t=60)[0] == 500, "web FS as firmware refused")
    check(req("/upload?t=fs", APP[:len(FS)].ljust(len(FS), b"\0"), t=60)[0] == 500, "firmware as web FS refused")
    t0 = time.time()
    r = req("/upload?t=fs", FS, t=120)
    check(r[0] == 200, "web FS upload %.1f s %s" % (time.time() - t0, r))
    same(littlefs=FS)
    loader_up()
    t0 = time.time()
    r = req("/upload", APP, t=120)
    check(r[0] == 200, "firmware upload %.1f s %s" % (time.time() - t0, r))
    app_up()
    esptool("verify-flash", hex(T["persist"].offset), tmp("persist.want", PERSIST))
    print("   persist unchanged after the app ran")


def t_token():
    """op 2 with a token, started by the app (a USB reset is a power-on for the ESP32 and drops the token)"""
    flash(APP, FS)
    app_up()
    check(req("/app/boot?label=loader", b"")[0] == 403, "refused without X-Confirm")
    r = json.loads(req("/app/boot?label=loader", b"", h={"X-Confirm": "loader"})[1])
    TOK = r["tok"]
    check(loader_up()["auth"] == 1 and len(TOK) == 32, "auth=1")
    for p in ("/upload", "/upload?t=fs", "/boot", "/retry", "/last", "/latest", "/wifi"):
        check(req(p, b"x" * 200, t=20)[0] == 401 and req(p, b"x" * 200, "f" * 32, 20)[0] == 401, "401 on " + p)
    check(req("/upload?t=fs", FS, TOK, 120)[0] == 200 and not time.sleep(5) and status().get("op") == 2, "web FS with token, still waiting for the app")
    check(req("/upload", APP, TOK, 120)[0] == 200, "firmware with token")
    check(app_up()["phase"] == "ok", "result ok")


def t_op6():
    """op 6 with a reset during the web FS"""
    release("r1", APP, FS)
    flash(b"", b"", cmd(6, "r1"))
    FAULT["/download/r1/fs.bin"] = "slow"
    wait("web FS download runs", lambda s: s.get("ph") == "d" and s["total"] == len(FS) and s["done"] > 100000)
    esptool("chip-id")
    n = HITS.count("/download/r1/app.bin")
    loader_up()
    FAULT.clear()
    check(app_up()["phase"] == "ok", "result ok")
    check(HITS.count("/download/r1/app.bin") == n == 1, "app not downloaded again (done bits)")
    esptool("verify-flash", hex(T["persist"].offset), tmp("persist.want", PERSIST))
    print("   persist unchanged")


def t_fsurl():
    """op 3: web FS only"""
    release("r1", APP, FS)
    flash(APP, b"", cmd(3, "r1"))
    check(app_up()["phase"] == "ok", "result ok")
    check("/download/r1/app.bin" not in HITS, "app not touched")


def t_offline():
    """op 1, server answers 404: the untouched old app comes back and knows why"""
    flash(APP, FS, cmd(1, "gone"))
    r = app_up(200)
    check(r["phase"] == "failed" and r["op"] == 1 and "404" in r["msg"] and r["tries"] == 3, "app reports the failure")


def t_size():
    """op 1, another file size than announced: refused before the erase"""
    release("r1", APP + b"x", FS)
    flash(APP, FS, cmd(1, "r1"))
    r = app_up()
    check(r["phase"] == "failed" and "expected" in r["msg"], "app reports the failure")


def t_flip():
    """op 1 with a flipped byte, no manifest: last good release"""
    release("bad", APP, FS, manifest=False)
    release("good", APP, FS, manifest=False)
    flash(APP, FS, {**cmd(1, "bad"), **last("good", APP)})
    FAULT["/download/bad/app.bin"] = "flip"
    r = app_up(240)
    check(r["phase"] == "failed" and "SHA-256" in r["msg"] and "last good" in r["msg"], "app reports both")


def t_nightly():
    """op 1, file replaced on the server: the current release next to it"""
    release("nightly", APP, FS)
    flash(APP, FS, cmd(1, "nightly", sha=bytes(32)))
    r = app_up(240)
    check(r["phase"] == "failed" and "release nightly installed" in r["msg"], "a file with another SHA-256 is not started; app reports both")


def t_cut():
    """op 1, connection cut half way, then the server is fine again"""
    release("r1", APP, FS)
    flash(APP, FS, cmd(1, "r1"))
    FAULT["/download/r1/app.bin"] = "cut"
    wait("first attempt failed", lambda s: "interrupted" in s.get("msg", ""))
    FAULT.clear()
    r = app_up()
    check(r["phase"] == "ok" and r["tries"] == 2, "second attempt")


def t_recover():
    """op 7: last good release by itself, once"""
    release("good", APP, FS)
    flash(b"", FS, {**cmd(7), **last("good", APP)})
    check(app_up()["phase"] == "ok", "last good installed")
    flash(APP, FS, {**cmd(7), **last("good", APP)})
    s = loader_up()
    check(s["rec"] == 1 and s["last"] == 1 and not HITS, "identical app: page only, %s" % s["msg"])
    check(req("/boot", b"")[0] == 200, "start anyway")
    app_up()


def t_crash():
    """new app panics before it confirms itself: last good release"""
    release("bad", CRASH, FS)
    release("good", APP, FS)
    flash(APP, FS, {**cmd(1, "bad", size=len(CRASH), sha=bytes.fromhex(sha(CRASH))), **last("good", APP)})
    app_up(240)
    wait("last good release fetched", lambda s: "/download/good/app.bin" in HITS, 240)
    time.sleep(5)
    app_up(240)
    time.sleep(45)
    app_up()
    print("   ", HITS)


def serial_until(*words, t=100):
    import serial
    t0, buf = time.time(), b""
    while time.time() - t0 < t and not any(w in buf for w in words):
        try:   # the native USB port of the S3 disappears during a reset
            with serial.Serial(A.port, 115200, timeout=1) as p:
                while time.time() - t0 < t and not any(w in buf for w in words):
                    buf += p.read(4096)
        except OSError:
            time.sleep(0.5)
    time.sleep(1)
    print("   " + buf.decode(errors="replace").replace("\n", "\n   "))
    return buf


def t_wifi():
    """Ethernet off, Wi-Fi client: address is taken from the serial output"""
    flash(APP, FS, cmd(2), {"ethEnbl": False, "wifiEnbl": True, "wifiSsid": A.ssid, "wifiPass": A.psk, "wifiDhcp": True})
    buf = serial_until(b"network up", b"AP XZG")
    check(b"network up: wifi" in buf, "Wi-Fi client connected")
    A.ip = buf.split(b"network up: wifi ")[1].split()[0].decode()
    loader_up()
    t0 = time.time()
    check(req("/upload", APP, t=240)[0] == 200, "firmware upload over Wi-Fi %.1f s" % (time.time() - t0))
    app_up()


def t_sta():
    """Ethernet off, client of the open network A.ssid (e.g. the access point of another loader); serial output only"""
    flash(APP, FS, cmd(1, "gone"), {"ethEnbl": False, "wifiEnbl": True, "wifiSsid": A.ssid, "wifiPass": "", "wifiDhcp": True})
    buf = serial_until(b"network up", b"AP XZG")
    check(b"network up: wifi" in buf, "Wi-Fi client connected")


def t_https():
    """op 1 from GitHub with the roots in `certs`: TLS and the redirect work, the foreign firmware is refused before the erase"""
    flash(APP, FS, cmd(1, size=0, url=A.https))
    r = app_up(240)
    check(r["phase"] == "failed" and "image:" in r["msg"], "https download reached the image check")


def t_ap():
    """no network: access point"""
    flash(net={"ethEnbl": False})
    check(b"AP XZG-LOADER-" in serial_until(b"AP XZG"), "access point")


for n in A.tests:
    f = globals()["t_" + n]
    print("== %s: %s" % (n, f.__doc__), flush=True)
    f()
    print("== %s PASS" % n, flush=True)
