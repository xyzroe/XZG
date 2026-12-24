#!/usr/bin/env python3
"""Bridge/HTTP speed bench for before/after build comparisons (TI gateway).

  bridge_bench.py <ip> [--port 6638] [-n 300]

- ZNP SYS_PING round trips over one TCP connection (median / p95 / max, ms)
- HTTP /api?action=1&param=chip round trips on a fresh connection (median / p95, ms)
- Big static file download (first /api-less asset found at /) throughput, KB/s
"""
import argparse, socket, statistics, sys, time, urllib.request
sys.path.insert(0, __file__.rsplit("/", 1)[0])
from bridge_test import rx, znp_frame


def pct(a, p):
    a = sorted(a)
    return a[min(len(a) - 1, int(len(a) * p))]


ap = argparse.ArgumentParser()
ap.add_argument("ip"); ap.add_argument("--port", type=int, default=6638); ap.add_argument("-n", type=int, default=300)
a = ap.parse_args()

s = socket.create_connection((a.ip, a.port), timeout=5); rx(s, 64, 0.5)
t = []
for _ in range(a.n):
    t0 = time.perf_counter(); s.sendall(znp_frame(0x21, 0x01)); r = rx(s, 7, 1.5)
    if b"\xfe\x02\x61\x01" in r:
        t.append((time.perf_counter() - t0) * 1000)
s.close()
print(f"znp ping  ok {len(t)}/{a.n}  med {statistics.median(t):.1f}  p95 {pct(t,.95):.1f}  max {max(t):.1f} ms")

h = []
for _ in range(a.n // 3):
    t0 = time.perf_counter()
    urllib.request.urlopen(f"http://{a.ip}/api?action=1&param=chip", timeout=5).read()
    h.append((time.perf_counter() - t0) * 1000)
print(f"http api  med {statistics.median(h):.1f}  p95 {pct(h,.95):.1f}  max {max(h):.1f} ms")

best = 0
for path in ("/js/main.js", "/js/app.js", "/index.html", "/"):
    try:
        t0 = time.perf_counter(); d = b"".join([urllib.request.urlopen(f"http://{a.ip}{path}", timeout=10).read() for _ in range(5)])
        dt = time.perf_counter() - t0
        print(f"http get {path}: {len(d)/dt/1024:.0f} KB/s ({len(d)//5} B x5)"); break
    except Exception as e:
        continue
