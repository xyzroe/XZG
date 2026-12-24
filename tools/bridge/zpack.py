#!/usr/bin/env python3
"""zpack.py IN OUT: 4-byte little-endian original length + zlib stream (level 9), for payload.c / ROM tinfl."""
import struct, sys, zlib
data = open(sys.argv[1], 'rb').read()
open(sys.argv[2], 'wb').write(struct.pack('<I', len(data)) + zlib.compress(data, 9))
