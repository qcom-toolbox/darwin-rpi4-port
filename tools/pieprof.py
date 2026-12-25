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
import shutil
import struct
import subprocess

a = argparse.ArgumentParser()
a.add_argument("notes")
a.add_argument("kernel")
a.add_argument("--pid", type=int)
a.add_argument("--top", type=int, default=25)
a = a.parse_args()
NM = shutil.which("llvm-nm") or shutil.which("nm") or "/usr/lib/pietoolchain/toolchain/prefix/bin/aarch64-apple-darwin-nm"
symbols = []
for line in subprocess.run([NM, "-n", a.kernel], capture_output=True, text=True).stdout.splitlines():
    f = line.split()
    if len(f) == 3 and f[1] in "tT" and not f[2].startswith("ltmp"):
        symbols.append((int(f[0], 16), f[2].lstrip("_")))
assert symbols, "no symbols from " + NM
starts = [s[0] for s in symbols]


def name(address):
    i = bisect.bisect_right(starts, address) - 1
    return symbols[i][1] if i >= 0 and address - starts[i] < 1 << 20 else hex(address)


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
    for f in {here} | {name(x) for x in n[7:6 + n[3]]}:
        below[f] += 1
for title, c in (("self, kernel", own), ("with callees, kernel", below), ("programs, by 4 KB of code", user)):
    print("\n" + title)
    for k, v in c.most_common(a.top):
        print("%6.1f %%  %s" % (100 * v / len(busy), hex(k) if isinstance(k, int) else k))
