#!/usr/bin/env python3
"""Look at the bridge page without a board: preview.py [--port 8134], then http://localhost:8134/?STATE with one of STATES.
The page asks /status; the answer is chosen by the state in the Referer. Edits of bridge.html and page.css show after a reload."""
import argparse, gzip, http.server, json, os, subprocess, sys, tempfile, urllib.parse

ap = argparse.ArgumentParser()
ap.add_argument("--port", type=int, default=8134)
a = ap.parse_args()
W = os.path.dirname(os.path.abspath(__file__))
START = dict(bridge=1, st=0, at=0, dry=0, cd=-1, cdt=30, can=1, cancel=0, retry=0, legacy=1, err=0, done=0, total=0, flash=0, layout=0, slot=0, size=0, ldr=0,
             copy=0, files=0, diff=-1, nvs=-1, net="eth 192.168.1.20", phy="-", ver="", bver="20261224", src="", lerr="", log="1 s: bridge 20261224\n",
             murl="", msg="bridge 20261224, reset reason 3, strapping 0x13",
             imported='network-config: {"ethEn":1,"wifiSsid":"","wifiPass":"***"}\nmqtt-config: {"server":"192.168.1.5","pass":"***"}\n')
CHECK = dict(START, st=3, at=2, phy="LAN8720", murl="https://github.com/xyzroe/XZG/releases/latest/download/manifest.json", msg="reading https://github.com/xyzroe/XZG/releases/latest/download/manifest.json")
PLAN = dict(CHECK, ver="20261224", src="legacy XZG (A)", flash=4, layout=4, slot=0x150000, size=787000, ldr=640000, copy=1, files=1, diff=7, nvs=310, msg="release 20261224 found, all files are there",
            log="1 s: bridge 20261224\n2 s: imported 41 of 78 legacy keys\n5 s: network: eth 192.168.1.20, PHY LAN8720\n6 s: release 20261224 found, all files are there\n")
PAST = dict(PLAN, copy=0, can=0, legacy=0, at=5)
ERR = "xzg-loader-esp32-20261224.bin: download interrupted"
STATES = dict(
    start=START, check=CHECK, checkerr=dict(CHECK, err=1, msg="HTTP 404", lerr="HTTP 404"),
    countdown=dict(PLAN, st=4, at=3, cd=23), canceling=dict(PLAN, st=4, at=3, cd=22, cancel=1),
    copy=dict(PLAN, st=5, at=5, can=0, legacy=0, msg="copying the bridge to app0 (787000 B) - do not power off"),
    stage=dict(PAST, st=6, done=271000, total=640000, msg="downloading xzg-loader-esp32-20261224.bin (640000 B)"),
    stageerr=dict(PAST, st=6, done=271000, total=640000, err=1, msg=ERR, lerr=ERR),
    finish=dict(PAST, st=7, msg="loader installed and verified, last step"),
    cancelled=dict(PLAN, st=9, at=4, can=0), failed=dict(START, st=10, at=0, can=0, msg="this board cannot be migrated (0x106): nothing changed"),
    failedretry=dict(PAST, st=10, at=7, retry=1, msg="bootloader or partition table could not be written; the old content is back, nothing is lost"),
    refused=dict(PAST, st=3, at=2, retry=1, msg="the bootloader does not start the loader of release 20261224. Try again, or wait for a newer release"),
    solo=dict(START, solo=1, err=1, msg="this ESP32 has only one CPU core (SOLO-1), the new firmware needs two: refused, nothing changed, the old firmware starts again"),
    sologone=dict(START, solo=1, st=10, can=0, legacy=0, retry=1, msg="this ESP32 has only one CPU core (SOLO-1), the new firmware needs two: refused, the old firmware is gone, flash it over USB"),
    dry=dict(PLAN, st=6, at=4, dry=1, done=1, total=4), drydone=dict(PLAN, st=8, at=6, dry=1, can=0),
    loader=dict(proto=2, ph="w", done=1200000, total=2600000, err=0, msg="installing the firmware"),
    loadererr=dict(proto=2, ph="i", done=0, total=0, err=1, msg="download interrupted"), done=None, old=None)


class H(http.server.BaseHTTPRequestHandler):
    def send(self, b, ctype, **h):
        self.send_response(200)
        for k, v in dict(h, Content_Type=ctype, Content_Length=str(len(b)), Cache_Control="no-store").items():
            self.send_header(k.replace("_", "-"), v)
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        u = urllib.parse.urlparse(self.path)
        st = urllib.parse.urlparse(self.headers.get("Referer", "")).query
        if u.path == "/status" and STATES.get(st):
            return self.send(json.dumps(STATES[st]).encode(), "application/json")
        if u.path == "/partinfo" and st in ("done", "old"):
            return self.send(json.dumps(dict(fw="20261224", app=[], **(dict(loader={}) if st == "done" else {}))).encode(), "application/json")
        if u.path != "/" or not u.query:
            return self.send(("<p>".join("<a href='/?%s'>%s</a>" % (s, s) for s in STATES)).encode(), "text/html")
        with tempfile.TemporaryDirectory() as d:
            subprocess.run([sys.executable, W + "/pack.py", W + "/bridge.html", d + "/p"], check=True)
            b = open(d + "/p", "rb").read()
        if not STATES.get(u.query):   # the page starts with the bridge, the firmware answers later
            b = gzip.compress(gzip.decompress(b).replace(b"var S=null", b"var S=" + json.dumps(STATES["finish" if u.query == "done" else "cancelled"]).encode()))
        self.send(b, "text/html; charset=utf-8", Content_Encoding="gzip")

    def do_POST(self):
        self.send(b"", "text/plain")

    def log_message(self, *x):
        pass


http.server.ThreadingHTTPServer(("127.0.0.1", a.port), H).serve_forever()
