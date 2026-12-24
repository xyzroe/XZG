#!/usr/bin/env python3
"""Config save round-trip: read each page, POST the same values to /saveParams, read again, diff.
Usage: save_roundtrip.py <ip> [pages...]   (default pages 1 2 3 4 7 8 9 10 12)"""
import sys, json, time, urllib.request, urllib.parse
ip = sys.argv[1]; pages = [int(p) for p in sys.argv[2:]] or [1, 2, 3, 4, 7, 8, 9, 10, 12]
def get(p):
    return json.load(urllib.request.urlopen(f"http://{ip}/api?action=0&page={p}", timeout=10))
def post(p, d):
    f = {"pageId": str(p)}
    for k, v in d.items():
        if isinstance(v, bool):
            if v: f[k] = "on"
        elif isinstance(v, (str, int, float)): f[k] = str(v)
    r = urllib.request.urlopen(urllib.request.Request(f"http://{ip}/saveParams", urllib.parse.urlencode(f).encode()), timeout=15)
    return r.status, r.read()[:80]
bad = 0
for p in pages:
    a = get(p); st = post(p, a); time.sleep(3)
    for _ in range(20):
        try: b = get(p); break
        except Exception: time.sleep(2)
    diff = {k: (a.get(k), b.get(k)) for k in set(a) | set(b) if a.get(k) != b.get(k)}
    print(p, st, "OK" if not diff else f"DIFF {diff}"); bad += bool(diff)
sys.exit(bad)
