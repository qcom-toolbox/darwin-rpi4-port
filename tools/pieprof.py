#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""What were the CPUs doing? Evaluates the notes of the kernel's sampling profiler (xnu/a72/a72_prof.c).
On the Pi, as root:   sysctl kern.pieprof=500; (the thing to look at); sysctl kern.pieprof=0
                      sysctl -b kern.pieprof_data > /tmp/prof
On the PC:            python3 tools/pieprof.py prof KERNEL [--pid N] [--top N]     (KERNEL: out/xnu/kernel.development.bcm2711)
Shares are of the time in which a CPU was not idle. "self": interrupted there. "with callees": somewhere below it."""
import argparse
import bisect
import collections
import struct

a = argparse.ArgumentParser()
a.add_argument("notes")
a.add_argument("kernel")
a.add_argument("--pid", type=int)
a.add_argument("--top", type=int, default=25)
a = a.parse_args()
k = open(a.kernel, "rb").read()
symbols, at = [], 32                            # from the Mach-O file's symbol table (LC_SYMTAB); only functions
for _ in range(struct.unpack_from("<I", k, 16)[0]):
    command, size = struct.unpack_from("<II", k, at)
    if command == 2:
        first, count, names = struct.unpack_from("<III", k, at + 8)
        for x in range(first, first + count * 16, 16):
            text, kind, section, _, value = struct.unpack_from("<IBBHQ", k, x)
            if kind & 0xEE == 0x0E and section:
                symbols.append((value, k[names + text:k.index(b"\0", names + text)].decode()))
    at += size
assert symbols, "no symbols in " + a.kernel
symbols.sort()
starts = [s[0] for s in symbols]


def name(address):
    i = bisect.bisect_right(starts, address) - 1
    return symbols[i][1].lstrip("_") if i >= 0 and address - starts[i] < 1 << 20 else hex(address)


raw = open(a.notes, "rb").read()
notes = [struct.unpack_from("<i4B15Q", raw, i) for i in range(0, len(raw) // 128 * 128, 128)]
idle = sum(n[4] for n in notes)
busy = [n for n in notes if not n[4] and (a.pid is None or n[0] == a.pid)]
print("%d notes, idle %.0f %%; busy: kernel %.0f %%, programs %.0f %%" % (
    len(notes), 100 * idle / max(len(notes), 1), 100 * sum(not n[2] for n in busy) / max(len(busy), 1),
    100 * sum(n[2] for n in busy) / max(len(busy), 1)))
by = collections.Counter((n[0], "program" if n[2] else "kernel") for n in busy)
print("by process:", ", ".join("%d %s %.0f %%" % (p, w, 100 * c / len(busy)) for (p, w), c in by.most_common(12)))
own, below, user = collections.Counter(), collections.Counter(), collections.Counter()
for n in busy:
    if n[2]:
        user[n[5] & ~0xFFF] += 1
        continue
    here = name(n[5])
    own[here] += 1
    # callers[0] is the link register: a caller that has no record yet, or the function itself. Only the records count.
    for f in {here} | {name(x) for x in n[7:6 + n[3]] if x}:
        below[f] += 1
for title, c in (("self, kernel", own), ("with callees, kernel", below), ("programs, by 4 KB of code", user)):
    print("\n" + title)
    for k, v in c.most_common(a.top):
        print("%6.1f %%  %s" % (100 * v / len(busy), hex(k) if isinstance(k, int) else k))
