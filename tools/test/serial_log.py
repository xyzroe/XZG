#!/usr/bin/env python3
"""Capture ESP32 serial output, optionally after a reset, and flag crashes.

Examples:
  tools/test/serial_log.py olimex --reset -t 40 -o /tmp/olimex.log
  tools/test/serial_log.py /dev/tty.usbserial-1120 -t 120

Device aliases come from docs/TESTBENCH.md (see DEVICES below).
Exit code: 0 = no crash markers, 2 = crash/assert/panic found, 1 = error.
Needs pyserial (PlatformIO penv or the IDF venv have it).
"""
import argparse
import re
import sys
import time

DEVICES = {
    "olimex": "/dev/tty.usbserial-1140",
    "uzg": "/dev/tty.usbserial-1120",
    "zigstar": "/dev/tty.usbserial-130",
}

CRASH_RE = re.compile(r"Guru Meditation|assert failed|abort\(\)|Backtrace:|panic|Stack canary|Task watchdog", re.I)
RESET_RE = re.compile(r"rst:0x[0-9a-f]+ \([A-Z_]+\)")
KEY_RE = re.compile(
    r"Try brd|config OK|config ERROR|Config error|Trying Zigbee|\[RCP\]|\[ESP\] FW|ETH MAC|"
    r"setup\] done|\[Time\]|checkFileSys|Downloading|E \(\d+\)|app_main|Ethernet"
)


def main():
    try:
        import serial
    except ImportError:
        print("pyserial missing: use ~/.platformio/penv/bin/python or the IDF venv python", file=sys.stderr)
        return 1

    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port", help="serial port or alias: " + ", ".join(DEVICES))
    ap.add_argument("-t", "--seconds", type=float, default=30)
    ap.add_argument("-b", "--baud", type=int, default=115200)
    ap.add_argument("--reset", action="store_true", help="pulse RTS (EN) before capture")
    ap.add_argument("-o", "--out", help="write full log to file")
    ap.add_argument("-q", "--quiet", action="store_true", help="print only the summary")
    args = ap.parse_args()

    port = DEVICES.get(args.port, args.port)
    s = serial.Serial(port, args.baud, timeout=0.2)
    if args.reset:
        s.dtr = False
        s.rts = True
        time.sleep(0.1)
        s.rts = False
    end = time.time() + args.seconds
    buf = b""
    while time.time() < end:
        buf += s.read(4096)
    s.close()

    text = buf.decode("utf-8", "replace")
    if args.out:
        with open(args.out, "w") as f:
            f.write(text)
    lines = text.splitlines()
    if not args.quiet:
        print(text)

    resets = [l for l in lines if RESET_RE.search(l)]
    crashes = [l for l in lines if CRASH_RE.search(l)]
    keys = [l for l in lines if KEY_RE.search(l)]
    print("\n===== summary =====")
    print(f"port={port} seconds={args.seconds} lines={len(lines)} resets={len(resets)} crashes={len(crashes)}")
    for l in resets + keys[:40]:
        print("  " + l[:200])
    for l in crashes:
        print("  CRASH: " + l[:200])
    return 2 if crashes else 0


if __name__ == "__main__":
    sys.exit(main())
