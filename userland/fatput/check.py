#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Checks a FAT32 image without fatput's code: both tables equal, every chain ends, no cluster used twice, none lost.
   check.py IMAGE     exit status 0: all right"""
import struct
import sys

b = open(sys.argv[1], "rb").read()
sector, per, reserved, tables = struct.unpack_from("<HBHB", b, 11)
total, size = struct.unpack_from("<II", b, 32)
root = struct.unpack_from("<I", b, 44)[0]
cluster, start, bytes_ = sector * per, reserved * sector, size * sector
data = start + tables * bytes_
count = (total * sector - data) // cluster
fat = [x & 0x0FFFFFFF for x in struct.unpack_from("<%dI" % (count + 2), b, start)]
bad = []
for t in range(1, tables):
    if b[start:start + bytes_] != b[start + t * bytes_:start + (t + 1) * bytes_]:
        bad.append("table %d differs" % t)
used = {}


def chain(c, who):
    out = []
    while 2 <= c < count + 2:
        if c in used:
            bad.append("cluster %d: %s and %s" % (c, used[c], who))
            return out
        used[c] = who
        out.append(c)
        c = fat[c]
    if c < 0x0FFFFFF8:
        bad.append("%s ends in %x" % (who, c))
    return out


def folder(c, path):
    d = b"".join(b[data + (x - 2) * cluster:data + (x - 1) * cluster] for x in chain(c, path + "/"))
    for i in range(0, len(d), 32):
        e = d[i:i + 32]
        if e[0] == 0:
            break
        if e[0] == 0xE5 or e[11] & 8 or e[0] == 0x2E:
            continue
        first = struct.unpack_from("<H", e, 20)[0] << 16 | struct.unpack_from("<H", e, 26)[0]
        name = path + "/" + e[:11].decode("latin1")
        if e[11] & 16:
            folder(first, name)
        else:
            length = struct.unpack_from("<I", e, 28)[0]
            n = len(chain(first, name)) if first else 0
            if n != (length + cluster - 1) // cluster:
                bad.append("%s: %d bytes in %d clusters" % (name, length, n))


folder(root, "")
lost = [c for c in range(2, count + 2) if fat[c] and c not in used]
if lost:
    bad.append("%d clusters in use without a file" % len(lost))
info = struct.unpack_from("<H", b, 48)[0] * sector
free = struct.unpack_from("<I", b, info + 488)[0]
if info and free not in (0xFFFFFFFF, sum(not x for x in fat[2:])):
    bad.append("%d clusters free, says the count" % free)
print("check: %d clusters of %d bytes, %d used; %s" % (count, cluster, len(used), "; ".join(bad[:8]) or "all right"))
sys.exit(bool(bad))
