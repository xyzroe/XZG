#!/usr/bin/env python3
"""Fail-closed migration of a board without USB from an older IDF table, watched over the network only.
usage: gate.py NAME --ip A.B.C.D --root RELEASE_DIR --bridge xzg_bridge.bin --phy RTL8201 --strap 0x12 [--board NAME]
               [--mode dry|real|hold|latecancel]
RELEASE_DIR is served by test/serve.py. Before the upload ctl.txt makes the server answer 404 for the app image: the bridge shows table, plan,
PHY and bootloader check, but cannot reach the countdown. The gate is opened only when every condition holds; if it stays shut (condition not met,
script dead, page lost) the old firmware starts by itself after three attempts. In the countdown a mismatch or a page lost for 4 s means POST /cancel.
dry: dry-run bridge, any slot, no gate; --strap auto: any value with MTDI (0x20) low, use the printed one for the real run. hold: never opens. latecancel: opens, then finds a mismatch in the countdown (both are rehearsals).
Exit 0 = the expected end. Log: NAME.log in the current directory."""
import argparse, html, http.client, json, os, re, sys, time
ap = argparse.ArgumentParser(); ap.add_argument("name")
for k in ("ip", "root", "bridge", "phy", "strap"): ap.add_argument("--" + k, required=True)
ap.add_argument("--board"); ap.add_argument("--mode", choices=["dry", "real", "hold", "latecancel"], default="real")
a = ap.parse_args()
if a.strap == "auto" and a.mode != "dry": sys.exit("--strap auto: dry run only")
T0 = time.time(); LOG = open(a.name + ".log", "a"); CTL = os.path.join(a.root, "ctl.txt")
TAG = open(os.path.join(a.root, "latest.txt")).read().strip()


def say(m):
    m = "%s [%5.1f] %s" % (time.strftime("%H:%M:%S"), time.time() - T0, m); print(m, flush=True); LOG.write(m + "\n"); LOG.flush()
def req(path, method="GET", body=None, t=2, host=None, headers={}):
    try:
        h, _, p = (host or a.ip).partition(":")
        c = http.client.HTTPConnection(h, int(p or 80), timeout=t); c.request(method, path, body, headers); r = c.getresponse()
        d = r.read().decode("utf8", "replace"); c.close(); return r.status, d
    except (OSError, http.client.HTTPException): return 0, ""
def js(path, t=6):
    try: return json.loads(req(path, t=t)[1])
    except ValueError: return {}
def stop(m, rc=1): say(m); sys.exit(rc)
def gate(shut):
    if shut: open(CTL, "w").write("esp32-16mb-%s.bin 404" % TAG)
    elif os.path.exists(CTL): os.remove(CTL)
def cancel():
    for _ in range(40):   # until the bridge says so or is gone; one lost request must not mean "go on"
        st, _d = req("/cancel", "POST", b"", 1); say("POST /cancel -> %s" % st)
        s = page()
        if s and not re.search(r"State: (check|countdown)", s): return
        time.sleep(0.3)
def page():
    st, d = req("/")
    if st != 200 or "XZG migration bridge" not in d: return ""
    return re.sub(r"[ \t]+", " ", html.unescape(re.sub(r"<style.*?</style>|<[^>]*>", "", d.replace("</p>", "\n").replace("<br>", "\n"), flags=re.S)).replace("\xa0", " "))


# ---- preflight, read only ----
srv = re.search(rb"http://(\d+\.\d+\.\d+\.\d+:\d+)", open(a.bridge, "rb").read())
srv = srv and srv[1].decode() or stop("no LAN server in the bridge image")
gate(a.mode != "dry")
mf, ap_ = req("/latest/download/manifest.json", host=srv)[0], req("/download/%s/xzg-esp32-16mb-%s.bin" % (TAG, TAG), host=srv, t=10)[0]
if mf != 200 or ap_ != (200 if a.mode == "dry" else 404): stop("release server %s: manifest %s, app %s" % (srv, mf, ap_))
p, r = js("/partinfo"), js("/api?action=1&param=root")
apps = {x["label"]: x for x in p.get("app", [])}
run = [l for l, x in apps.items() if x.get("running")]
say("old: fw %s, board %s, runs %s, states %s, NVS %s/%s, update %s" % (p.get("fw"), p.get("board"), run, {l: (x.get("version"), x.get("state")) for l, x in apps.items()},
    r.get("espNvsUsed"), r.get("espNvsSize"), r.get("updState")))
if "loader" in p or set(apps) != {"app0", "app1"} or len(run) != 1: stop("not the old layout")
if any(x.get("state") != "valid" or x.get("empty") for x in apps.values()) or not apps[run[0]].get("boot"): stop("a slot is not valid")
if a.mode != "dry" and run != ["app1"]: stop("the old firmware must run from app1, so that the bridge lands in app0")
if a.board and p.get("board") != a.board: stop("board profile")
if r.get("updState") != "idle": stop("the old firmware is busy with an update")
if not r.get("espNvsSize") or r["espNvsUsed"] > 350: stop("NVS too full")
oldfw = p["fw"]
# ---- upload ----
img = open(a.bridge, "rb").read()
say("upload %d B: %s" % (len(img), req("/update", "POST", img, 120, headers={"Content-Type": "application/octet-stream"})))
WANT = ["IDF 8 MB, two slots (zb8mb); flash 16 MB, layout 16 MB; bridge at ", "PHY " + a.phy + "\n", "network: eth " + a.ip + ",", "strapping " + a.strap + "\n",
        "last step: 2 bootloader sectors differ", "-> 0xcb0000", "board found"] + (["bridge at 0x10000 ("] if a.mode != "dry" else ["(dry run)"])
def missing(s):
    m = [w.strip() for w in WANT if w not in s]
    if a.strap == "auto":
        v = re.search(r"strapping (0x[0-9a-f]+)\n", s); m = [x for x in m if x != "strapping auto"]
        if not v or int(v[1], 16) & 0x20: m.append("strapping")
    return m + (["self-copy"] if a.mode != "dry" and "is copied to app0" in s else [])
seen = 0; last = ""; opened = False; good = t_up = time.time(); past = False; seen_all = False; alltext = ""
while time.time() - t_up < 1500:
    s = page(); now = time.time()
    if s:
        good = now
        st = re.search(r"State: (.*?)(?: \(DRY| {1,2}Network| Network)", s); st = st and st[1].strip() or "?"
        i = s.find("Log"); lg = s[i + 3:s.find("Imported settings")] if i >= 0 else ""
        for l in lg.splitlines():
            if l.strip() and l not in last: say("  page: " + l.strip())
        last = lg
        m = missing(s)
        if st == "check" and a.mode in ("real", "latecancel") and not opened and "last step:" in s:
            if not m and "HTTP 404" in s: gate(False); opened = True; say("ALL CONDITIONS HOLD, gate opened")
            else: say("gate stays shut, missing: %s" % (m or "404 of the gate"))
        if "Point of no return in" in s:
            cd = re.search(r"Point of no return in (\d+)", s)[1]
            if a.mode == "latecancel": m = m + ["REHEARSAL"]
            if a.mode != "dry" and (m or "all files are there" not in s or not opened): say("countdown %s: MISMATCH %s" % (cd, m)); cancel()
            elif int(cd) % 10 == 0 or int(cd) < 4: say("countdown %s, all conditions hold" % cd)
        if "POINT OF NO RETURN - do not" in s and not past and a.mode != "dry": past = True; say("point of no return passed")
        if past:
            dl = re.search(r"Download: .*", s)
            if dl and int(now) % 4 == 0: say("  " + dl[0])
    elif opened and not past and now - good > 4 and now - good < 60:   # behind the point of no return the bridge ignores it
        say("page lost after the gate was opened"); cancel()
    if not s:
        p = js("/partinfo", 2)
        if p.get("fw") and "loader" in p: say("NEW LAYOUT: %s" % p["fw"]); gate(False); sys.exit(a.mode != "real")
        if p.get("fw") == oldfw and now - t_up > 15:
            gate(False); r = [x["label"] for x in p["app"] if x.get("running")]; say("old firmware is back, runs %s" % r)
            if a.mode == "dry":
                ok = seen_all and "State: dry-run done" in alltext and "downloading xzg-esp32-16mb" in alltext; stop("DRY RUN " + ("PASS" if ok else "FAIL"), not ok)
            stop("cancelled or never opened", a.mode == "real")
        if past and int(now) % 5 == 0:
            st, d = req("/status"); d and "loader" in d.lower() and say("  loader: " + d[:160])
    else:
        if "downloading" in s: alltext += s
        seen_all = seen_all or (not missing(s) and "all files are there" in s)
    time.sleep(0.8)
stop("TIMEOUT")
