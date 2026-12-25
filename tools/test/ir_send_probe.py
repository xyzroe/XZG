#!/usr/bin/env python3
"""Bench check: infrared sends must never be refused by a release check.
  ir_send_probe.py <ip>            restart the board, send for 200 s from the first answer
  ir_send_probe.py <ip> --check    no restart: start a manual update check, send for 45 s
Sends one NEC code (address 0x13, unused) a second over the web API. Exit 1 when a send was refused.
Board without web login, IR transmitter pin set."""
import json, sys, time, urllib.error, urllib.request


def nec(addr, cmd):
    v = addr | (addr ^ 255) << 8 | cmd << 16 | (cmd ^ 255) << 24
    t = [9000, -4500]
    for i in range(32):
        t += [562, -1687 if v >> i & 1 else -562]
    return t + [562]


def call(path, data=None):
    try:
        with urllib.request.urlopen(urllib.request.Request(BASE + path, data=data), timeout=6) as r:
            return r.status, r.read().decode("utf-8", "replace")
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode("utf-8", "replace")


BASE = "http://" + sys.argv[1]
check = "--check" in sys.argv
body = json.dumps({"timings": nec(0x13, 0x77)}).encode()
call("/api?action=8&cmd=%d" % (21 if check else 3))
if not check:
    time.sleep(2.5)  # the restart comes about 1 s after the answer
counts, last, first = {}, None, None
t0 = time.time()
while first is None or time.time() - first < (45 if check else 200):
    t = time.time()
    if first is None and t - t0 > 60:
        sys.exit("no answer from the board")
    try:
        code, text = call("/api/ir/send", body)
        first = first or t
        res = "%d %s" % (code, "ok" if code == 200 else json.loads(text).get("reason"))
        state = json.loads(call("/api?action=1&param=root")[1])
        info = "uptime %.1f s, update %s" % (state["uptime"] / 1000, state["updState"])
    except (OSError, ValueError) as e:
        res, info = "no answer", type(e).__name__
    if first is not None:
        counts[res] = counts.get(res, 0) + 1
    if (res, info.split(",")[-1]) != last:
        print("%6.1f  %-14s %s" % (t - t0, res, info), flush=True)
        last = (res, info.split(",")[-1])
    time.sleep(max(0, 1 - (time.time() - t)))
print(counts)
sys.exit(set(counts) != {"200 ok"})
