"""Hardware proof (b), capture side: hard-reset the board over USB (RTS pulse, IO0 high: the same sequence the page sends
with Web Serial setSignals after a flash) and record the console for N seconds. Read-only.
usage: python capture_boot.py <port> <seconds> <out.log>   (parse: node parse_log.mjs <out.log>)"""
import sys, time, serial
port, secs, out = sys.argv[1], float(sys.argv[2]), sys.argv[3]
s = serial.Serial(port, 115200, timeout=0.2)
s.dtr = False; s.rts = True; time.sleep(0.12); s.rts = False
d, t = b"", time.time()
while time.time() - t < secs:
    d += s.read(4096)
open(out, "wb").write(d)
print(len(d), "bytes")
