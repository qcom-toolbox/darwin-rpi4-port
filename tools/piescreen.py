#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""piescreen.py RAW PICTURE.png: makes a PNG of the Pi's screen.
On the Pi, as root:  sysctl -b kern.piescreen > RAW   (xnu/a72/a72_screen_sysctl.c)
RAW: width, height, bytes per row, bits per pixel, 32 bits each; then the rows, blue green red and an unused byte."""
import struct, sys, zlib

data = open(sys.argv[1], "rb").read()
width, height, stride, depth = struct.unpack_from("<4I", data)
if depth != 32 or len(data) < 16 + stride * height:
    sys.exit("%d bits, %d bytes for %d rows of %d" % (depth, len(data), height, stride))
rows = bytearray()
for y in range(height):
    row = data[16 + y * stride:16 + y * stride + width * 4]
    out = bytearray(width * 3)
    out[0::3], out[1::3], out[2::3] = row[2::4], row[1::4], row[0::4]
    rows += b"\0" + out

def chunk(kind, body):
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

open(sys.argv[2], "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
                              + chunk(b"IDAT", zlib.compress(bytes(rows))) + chunk(b"IEND", b""))
print("%d x %d" % (width, height))
