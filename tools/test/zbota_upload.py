#!/usr/bin/env python3
"""Zigbee end-device OTA helper for the XZG HTTP API (docs/ZIGBEE_OTA_PLAN.md 5.2).

  zbota_upload.py <ip> <ieee> upload <file.ota> [--chunk 32768]
  zbota_upload.py <ip> <ieee> start [--force]
  zbota_upload.py <ip> <ieee> watch [--until done,failed,cancelled] [--timeout 3600]
  zbota_upload.py <ip> <ieee> status|query|cancel|keep|delete
  zbota_upload.py <ip> <ieee> tune [--block N] [--period MS]
  zbota_upload.py <ip> <ieee> run <file.ota> [--force] [--block N] [--period MS]   (upload+start+watch)

The file is sent as-is (the device strips any vendor prefix before the OTA magic).
watch prints one line per poll: state, pct, B/s, ETA, coordinator heap (espHeapUsed/Min).
"""
import argparse, json, sys, time, urllib.error, urllib.request


def call(ip, path, body=None, method=None, t=30):
    req = urllib.request.Request(f"http://{ip}{path}", body, method=method or ("POST" if body is not None else "GET"))
    if body is not None:
        req.add_header("Content-Type", "application/octet-stream")
    try:
        with urllib.request.urlopen(req, timeout=t) as r:
            return r.status, r.read().decode(errors="replace")
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode(errors="replace")


def js(ip, path, body=None, method=None):
    for i in range(5):  # the device drops a connection now and then (busy httpd): retry
        try:
            c, b = call(ip, path, body, method)
            break
        except OSError:
            if i == 4:
                raise
            time.sleep(2)
    try:
        return c, json.loads(b)
    except ValueError:
        return c, {"raw": b}


def heap(ip):
    c, r = js(ip, "/api?action=1&param=root")
    return (r.get("espHeapUsed"), r.get("espHeapMin"), r.get("persistUsed")) if c == 200 else (None, None, None)


def upload(a):
    data = open(a.file, "rb").read()
    total, off, t0 = len(data), 0, time.time()
    while off < total:
        n = min(a.chunk, total - off)
        c, r = js(a.ip, f"/api/zbota/upload?ieee={a.ieee}&off={off}&total={total}", data[off:off + n], "POST")
        if c != 200 or not r.get("ok"):
            sys.exit(f"upload failed at {off}: HTTP {c} {r}")
        off = r.get("off", off + n)
        print(f"\rupload {off}/{total} ({off * 100 // total}%)", end="", flush=True)
    print(f"\nupload done {total} B in {time.time() - t0:.1f}s")
    c, r = js(a.ip, f"/api/zbota/status?ieee={a.ieee}")
    print("file:", json.dumps(r.get("file")))
    return r


def watch(a):
    until = set(a.until.split(","))
    t0, last = time.time(), None
    hmax = 0
    while time.time() - t0 < a.timeout:
        c, r = js(a.ip, f"/api/zbota/status?ieee={a.ieee}")
        hu, hm, pu = heap(a.ip)
        hmax = max(hmax, hu or 0)
        line = (f"{time.time() - t0:7.1f}s {r.get('state')} {r.get('pct')}% off={r.get('off')}/{r.get('total')} "
                f"{r.get('bytes_per_s')}B/s eta={r.get('eta_s')}s blk={r.get('block_size')} per={r.get('block_period_ms')} "
                f"zcl={r.get('zcl')} heapUsed={hu}K min={hm}K persist={pu}K")
        if line.split(" ", 1)[1] != last:
            print(line, flush=True)
            last = line.split(" ", 1)[1]
        if r.get("state") in until:
            print(f"final {r.get('state')} after {time.time() - t0:.1f}s, heapUsed max {hmax}K; dev={json.dumps(r.get('dev'))}")
            return r
        time.sleep(a.interval)
    sys.exit("watch timeout")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("ip"); p.add_argument("ieee"); p.add_argument("cmd"); p.add_argument("file", nargs="?")
    p.add_argument("--chunk", type=int, default=32768); p.add_argument("--force", action="store_true")
    p.add_argument("--block", type=int); p.add_argument("--period", type=int)
    p.add_argument("--until", default="done,failed,cancelled,idle"); p.add_argument("--timeout", type=float, default=3600)
    p.add_argument("--interval", type=float, default=5)
    a = p.parse_args()
    a.chunk = min(a.chunk, 32768)
    q = f"?ieee={a.ieee}"
    if a.cmd in ("tune", "run") and (a.block or a.period is not None):
        tq = "&".join(f"{k}={v}" for k, v in (("block", a.block), ("period", a.period)) if v is not None)
        print("tune:", js(a.ip, f"/api/zbota/tune?{tq}", b"", "POST"))
    if a.cmd == "upload":
        upload(a)
    elif a.cmd == "run":
        upload(a)
        print("start:", js(a.ip, f"/api/zbota/start{q}&force={int(a.force)}", b"", "POST"))
        a.until = "done,failed,cancelled"
        watch(a)
    elif a.cmd == "start":
        print(js(a.ip, f"/api/zbota/start{q}&force={int(a.force)}", b"", "POST"))
    elif a.cmd == "watch":
        watch(a)
    elif a.cmd == "status":
        print(json.dumps(js(a.ip, f"/api/zbota/status{q}")[1], indent=1))
    elif a.cmd in ("query", "keep", "delete"):
        print(js(a.ip, f"/api/zbota/{a.cmd}{q}", b"", "POST"))
    elif a.cmd == "cancel":
        print(js(a.ip, "/api/zbota/cancel", b"", "POST"))
    elif a.cmd != "tune":
        sys.exit(f"unknown command {a.cmd}")


if __name__ == "__main__":
    main()
