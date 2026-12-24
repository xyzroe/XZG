#!/usr/bin/env python3
"""TCP<->UART bridge check against a TI CC26xx on the gateway.

  bridge_test.py <ip> [--port 6638] [--bsl]

1. Z-Stack ZNP SYS_PING over the TCP port (application firmware, 115200).
2. --bsl: reset/BSL via the HTTP API (cmd 2), ROM bootloader autobaud (0x55 0x55 -> 0xCC) and
   GET_CHIP_ID (0x28), then reset back to the application (cmd 1).
Exit code 0 = all requested checks passed.
"""
import argparse, socket, sys, time, urllib.request


def rx(s, n, timeout):
    s.settimeout(timeout)
    buf = b""
    end = time.time() + timeout
    while len(buf) < n and time.time() < end:
        try:
            d = s.recv(256)
        except socket.timeout:
            break
        if not d:
            break
        buf += d
    return buf


def cmd(ip, c):
    with urllib.request.urlopen(f"http://{ip}/api?action=8&cmd={c}", timeout=10) as r:
        return r.read().decode()


def znp_frame(c0, c1, payload=b""):
    body = bytes([len(payload), c0, c1]) + payload
    fcs = 0
    for b in body:
        fcs ^= b
    return b"\xfe" + body + bytes([fcs])


def ping(ip, port, tries=4):
    r = b""
    for _ in range(tries):
        s = socket.create_connection((ip, port), timeout=5)
        rx(s, 64, 0.5)  # drop anything pending (e.g. SYS_RESET_IND after a reset)
        s.sendall(znp_frame(0x21, 0x01))  # SYS_PING
        r = rx(s, 7, 1.5)
        s.close()
        if b"\xfe\x02\x61\x01" in r:
            break
    ok = b"\xfe\x02\x61\x01" in r
    print("ZNP SYS_PING reply:", r.hex() or "(none)", "OK" if ok else "FAIL")
    return ok


def bsl(ip, port):
    print("enter BSL:", cmd(ip, 2))
    s = socket.create_connection((ip, port), timeout=5)
    rx(s, 64, 0.3)  # drop anything pending
    s.sendall(b"\x55\x55")
    a = rx(s, 2, 1.5)
    print("autobaud reply:", a.hex() or "(none)")
    ok = a == b"\x00\xcc"  # BSL ACK
    if ok:
        s.sendall(bytes([0x03, 0x28, 0x28]))  # GET_CHIP_ID
        r = rx(s, 8, 1.5)
        print("chip id reply:", r.hex() or "(none)")
        # ACK (00 CC) + packet [len][checksum][4-byte chip id]
        ok = len(r) >= 8 and r[:2] == b"\x00\xcc" and r[2] == 6 and r[3] == sum(r[4:8]) & 0xFF
        if ok:
            print("chip id: 0x%s" % r[4:8].hex())
            s.sendall(b"\x00\xcc")
    s.close()
    print("reset to application:", cmd(ip, 1))
    time.sleep(1)
    print("BSL check", "OK" if ok else "FAIL")
    return ok


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("ip")
    ap.add_argument("--port", type=int, default=6638)
    ap.add_argument("--bsl", action="store_true")
    a = ap.parse_args()
    res = [ping(a.ip, a.port)]
    if a.bsl:
        res.append(bsl(a.ip, a.port))
        res.append(ping(a.ip, a.port))
    sys.exit(0 if all(res) else 1)
