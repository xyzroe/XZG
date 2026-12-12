#!/usr/bin/env python3
"""Fake Z-Stack ZNP over TCP for the host harness (synthetic stage-1 test, no radio).
Emulates: reset/ping/version/device info, NV read/write, form (startup -> state 9), permit join,
then announces one Tuya plug (_TZ3000_okaz9tjs / TS011F), answers ZDO node/active ep/simple desc,
Basic read, On/Off commands (reports the new state) and sends a temperature-like attribute report.
Usage: fake_znp.py [port]   (default 6639)"""
import socket, struct, sys, threading, time

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 6639
COORD_IEEE = 0x00124b00feedc0de
DEV_IEEE, DEV_NWK = 0xa4c138000000beef, 0x4d2a
MANUF, MODEL = b"_TZ3000_okaz9tjs", b"TS011F"
st = {"formed": False, "ch": 11, "pan": 0x1a62, "ext": 0xdddddddddddddddd, "joined": False, "onoff": 0}

def frame(cmd, data=b""):
    b = bytes([len(data), cmd >> 8, cmd & 0xFF]) + data
    fcs = 0
    for x in b: fcs ^= x
    return b"\xfe" + b + bytes([fcs])

def log(*a): print("fake_znp:", *a, flush=True)

def serve(c):
    tx = lambda cmd, d=b"": c.sendall(frame(cmd, d))
    def later(dt, cmd, d):
        threading.Timer(dt, lambda: tx(cmd, d)).start()
    def zdo_rsp(cluster, payload, seq):
        later(0.05, 0x45FF, struct.pack("<HBHBBH", DEV_NWK, 0, cluster, 0, seq, 0) + payload)
    def zcl_in(cluster, zcl, ep=1):
        # AF_INCOMING_MSG: group2 cluster2 src2 srcEp dstEp bcast lqi sec ts4 tsn len data
        later(0.05, 0x4481, struct.pack("<HHHBBBBBIBB", 0, cluster, DEV_NWK, ep, 1, 0, 150, 0, 0, 0, len(zcl)) + zcl)
    buf = b""
    while True:
        d = c.recv(512)
        if not d: return
        buf += d
        while True:
            i = buf.find(b"\xfe")
            if i < 0 or len(buf) < i + 5: break
            ln = buf[i + 1]
            if len(buf) < i + 5 + ln: break
            cmd = (buf[i + 2] << 8) | buf[i + 3]; data = buf[i + 4:i + 4 + ln]; buf = buf[i + 5 + ln:]
            if cmd == 0x4100:
                st["joined"] = False
                later(0.3, 0x4180, bytes([0, 2, 1, 2, 7, 1]))
            elif cmd == 0x2101: tx(0x6101, b"\x59\x06")
            elif cmd == 0x2102: tx(0x6102, bytes([2, 1, 2, 7, 1]) + struct.pack("<I", 20260105))
            elif cmd == 0x2700:
                tx(0x6700, b"\x00" + struct.pack("<QHBBB", COORD_IEEE, 0, 7, 9 if st["formed"] else 0, 0))
            elif cmd == 0x2108:
                nid = struct.unpack("<H", data[:2])[0]
                if nid == 0x21 and st["formed"]:
                    nib = bytearray(116); nib[24] = st["ch"]; nib[36:38] = struct.pack("<H", st["pan"]); nib[57:65] = struct.pack("<Q", st["ext"])
                    tx(0x6108, bytes([0, len(nib)]) + bytes(nib))
                else: tx(0x6108, b"\x0a\x00")
            elif cmd == 0x2109:
                nid = struct.unpack("<H", data[:2])[0]; val = data[4:]
                if nid == 0x83: st["pan"] = struct.unpack("<H", val[:2])[0]
                if nid == 0x2D: st["ext"] = struct.unpack("<Q", val[:8])[0]
                if nid == 0x84: st["ch"] = struct.unpack("<I", val[:4])[0].bit_length() - 1
                tx(0x6109, b"\x00")
            elif cmd == 0x2540:
                st["formed"] = True; tx(0x6540, b"\x00"); later(0.2, 0x45C0, b"\x09")
                log("network up ch %d pan %04x" % (st["ch"], st["pan"]))
            elif cmd == 0x2536:
                tx(0x6536, b"\x00")
                if data[3] and not st["joined"]:
                    st["joined"] = True; log("permit join -> device announce")
                    later(1.0, 0x45C1, struct.pack("<HHQB", DEV_NWK, DEV_NWK, DEV_IEEE, 0x8e))
            elif cmd == 0x2401:
                dst, dep, sep, cl, tsn, _o, _r, n = struct.unpack("<HBBHBBBB", data[:10]); pl = data[10:10 + n]
                tx(0x6401, b"\x00"); later(0.02, 0x4480, bytes([0, sep, tsn]))
                if dep == 0:
                    seq = pl[0]
                    if cl == 0x0002: zdo_rsp(0x8002, struct.pack("<BH", 0, DEV_NWK) + bytes([1, 0x40, 0x8e]) + struct.pack("<HBHHHB", 0x1002, 82, 82, 0x2c00, 82, 0), seq)
                    elif cl == 0x0005: zdo_rsp(0x8005, struct.pack("<BHBB", 0, DEV_NWK, 1, 1), seq)
                    elif cl == 0x0004:
                        ins = [0x0000, 0x0003, 0x0004, 0x0005, 0x0006, 0x0702, 0x0B04]; outs = [0x0019, 0x000A]
                        sd = struct.pack("<BHHB", 1, 0x0104, 0x0051, 1) + bytes([len(ins)]) + struct.pack("<%dH" % len(ins), *ins) + bytes([len(outs)]) + struct.pack("<%dH" % len(outs), *outs)
                        zdo_rsp(0x8004, struct.pack("<BHB", 0, DEV_NWK, len(sd)) + sd, seq)
                    log("ZDO req %04x" % cl)
                else:
                    fc, ztsn = pl[0], pl[1] if not pl[0] & 0x04 else pl[3]
                    zc = pl[2] if not pl[0] & 0x04 else pl[4]
                    log("ZCL cl %04x fc %02x cmd %02x payload %s" % (cl, fc, zc, pl.hex()))
                    if cl == 0x0000 and zc == 0x00:
                        ids = struct.unpack("<%dH" % ((len(pl) - 3) // 2), pl[3:])
                        r = b""
                        for a in ids:
                            if a == 4: r += struct.pack("<HBB", a, 0, 0x42) + bytes([len(MANUF)]) + MANUF
                            elif a == 5: r += struct.pack("<HBB", a, 0, 0x42) + bytes([len(MODEL)]) + MODEL
                            elif a == 7: r += struct.pack("<HBBB", a, 0, 0x30, 1)
                            elif a == 0x4000: r += struct.pack("<HBB", a, 0, 0x42) + b"\x041.0a"
                            else: r += struct.pack("<HB", a, 0x86)
                        zcl_in(0x0000, bytes([0x18, ztsn, 0x01]) + r)
                    elif cl == 0x0006 and fc & 0x01 and zc in (0, 1, 2):
                        st["onoff"] = {0: 0, 1: 1, 2: st["onoff"] ^ 1}[zc]
                        zcl_in(0x0006, bytes([0x18, ztsn, 0x0b, zc, 0]))
                        zcl_in(0x0006, bytes([0x18, (ztsn + 1) & 0xFF, 0x0a]) + struct.pack("<HBB", 0, 0x10, st["onoff"]))
                        log("relay -> %s" % ("on" if st["onoff"] else "off"))
                    elif cl == 0x0006 and zc == 0x00:
                        zcl_in(0x0006, bytes([0x18, ztsn, 0x01]) + struct.pack("<HBBB", 0, 0, 0x10, st["onoff"]))
            else:
                if cmd & 0xE000 == 0x2000: tx(cmd | 0x4000, b"\x00")

s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(("127.0.0.1", PORT)); s.listen(1)
log("listening on %d" % PORT)
while True:
    c, _ = s.accept(); log("client connected")
    # periodic power report once the device exists
    def rep(c=c):
        while True:
            time.sleep(5)
            if st["joined"]:
                z = bytes([0x18, 0x55, 0x0a]) + struct.pack("<HBH", 0x050B, 0x29, 123)
                try: c.sendall(frame(0x4481, struct.pack("<HHHBBBBBIBB", 0, 0x0B04, DEV_NWK, 1, 1, 0, 140, 0, 0, 0, len(z)) + z))
                except OSError: return
    threading.Thread(target=rep, daemon=True).start()
    try: serve(c)
    except Exception as ex: log("error", repr(ex))
    log("client gone")
