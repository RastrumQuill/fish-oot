#!/usr/bin/env python3
"""cartsum.py ROM.z64: the sum the hw_cartcheck ROM's passes should all give (its first 32 MB, as the console reads
them: fishmod/scripts/hw_cartcheck.inc.c, src/code/fishmod_debug_cartcheck.inc.c)."""
import struct
import sys

data = open(sys.argv[1], "rb").read()[:0x2000000]
data += b"\xFF" * (0x2000000 - len(data))
s = 0
for (w,) in struct.iter_unpack(">I", data):
    s = (((s << 1) | (s >> 31)) & 0xFFFFFFFF) ^ w
print("%08X" % s)
