#!/usr/bin/env python3
"""UDP log receiver for XZG netlog (Logs page -> UDP sink).
Writes <dir>/<prefix>-YYYYMMDD.log with a local timestamp per line, keeps <days> days.
Usage: logrecv.py [--port 6789] [--dir ~/xzg_development/logs] [--prefix xzg-80] [--src 192.168.168.80] [--days 7]
Lines from other senders go to <prefix>-<ip>-... only if --src is not set; with --src they are ignored.
"""
import argparse, datetime, glob, os, socket, time


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--port", type=int, default=6789)
    a.add_argument("--dir", default=os.path.expanduser("~/xzg_development/logs"))
    a.add_argument("--prefix", default="xzg-80")
    a.add_argument("--src", default="192.168.168.80")
    a.add_argument("--days", type=int, default=7)
    o = a.parse_args()
    os.makedirs(o.dir, exist_ok=True)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", o.port))
    day, f = None, None
    while True:
        data, (ip, _) = s.recvfrom(4096)
        if o.src and ip != o.src:
            continue
        now = datetime.datetime.now()
        d = now.strftime("%Y%m%d")
        if d != day:
            if f:
                f.close()
            day = d
            f = open(os.path.join(o.dir, f"{o.prefix}-{d}.log"), "a", buffering=1)
            cut = time.time() - o.days * 86400
            for p in glob.glob(os.path.join(o.dir, f"{o.prefix}-*.log")):
                if os.path.getmtime(p) < cut:
                    os.remove(p)
        ts = now.strftime("%H:%M:%S.%f")[:-3]
        for line in data.decode("utf-8", "replace").splitlines():
            if line.strip():
                f.write(f"{ts} {line.rstrip()}\n")


if __name__ == "__main__":
    main()
