#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""relocate.py ONE TWO BASE: the gpurun script ONE, made for the GPU address BASE, with every address in it written
relative to the buffer (@A+offset). TWO is the same script made for BASE + 0x1000000: an address differs from its twin
in its highest byte only, and nothing else differs."""
import sys

def read(name):
    memory, rest = {}, []
    for line in open(name):
        w = line.split()
        if w[0] == "bytes":
            for i, v in enumerate(w[3:]):
                memory[int(w[2]) + i] = int(v, 16)
        else:
            rest.append(w)
    return memory, rest

one, rest = read(sys.argv[1])
two, rest2 = read(sys.argv[2])
base = int(sys.argv[3], 0)
at = sorted(set(one) | set(two))
address = {}
for p in at:
    a, b = one.get(p, 0), two.get(p, 0)
    if a != b:
        if (a + 1) & 255 != b:
            sys.exit("byte %d: %02x and %02x: not an address" % (p, a, b))
        address[p - 3] = sum(one.get(p - 3 + i, 0) << 8 * i for i in range(4)) - base
        if not 0 <= address[p - 3] < 1 << 28:
            sys.exit("byte %d: address outside the buffer" % p)
taken = {p + i for p in address for i in range(4)}
print(" ".join(rest[0]))
p, end = 0, at[-1] + 1
out, start = [], None
def flush():
    global out, start
    if out:
        print("bytes A %d %s" % (start, " ".join(out)))
    out, start = [], None
for p in range(end):
    if p in address:
        if start is None: start = p
        out.append("@A+%d" % address[p])
    elif p in taken:
        continue
    elif p in one:
        if start is None: start = p
        out.append("%x" % one[p])
    else:
        flush()
    if len(out) >= 64 and p + 1 not in taken: flush()
flush()
for w in rest[1:]:
    if w[0] == "render":
        w = ["render"] + ["@A+%d" % (int(v, 16) - base) if i != 5 else v for i, v in enumerate(w[1:])]
    print(" ".join(w))
print("# %d addresses" % len(address), file=sys.stderr)
