#!/usr/bin/env python3
"""Build xzg-certs.bin (16 KB certs partition, two identical 8 KB copies) from a PEM bundle.
usage: mkcerts.py roots.pem out.bin [seq]   (format: main/certs_fmt.h)"""
import hashlib, struct, sys
pem = open(sys.argv[1], 'rb').read().strip() + b'\n\0'
seq = int(sys.argv[3]) if len(sys.argv) > 3 else 1
COPY, HDR = 0x2000, 48
assert len(pem) <= COPY - HDR, 'roots too large: %d' % len(pem)
hdr = struct.pack('<IHHII32s', 0x43475A58, 1, HDR, seq, len(pem), hashlib.sha256(pem).digest())
copy = (hdr + pem).ljust(COPY, b'\xff')
open(sys.argv[2], 'wb').write(copy + copy)
print('%s: %d roots, %d B payload, seq %d' % (sys.argv[2], pem.count(b'BEGIN CERTIFICATE'), len(pem), seq))
