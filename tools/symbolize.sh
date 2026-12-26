#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Symbolize xnu panic backtrace addresses with the kernel's own symbol table (unslid kernel:
# American Pi(e) loads it at its link address, "Kernel text base 0xfffffff007004000").
#   tools/symbolize.sh KERNEL < panic.txt        (reads lr:/caller/PC= addresses from a panic log)
#   tools/symbolize.sh KERNEL 0xfffffff0075ecfe4 ...
set -euo pipefail
K=${1:?kernel}; shift
NM=/usr/lib/pietoolchain/toolchain/prefix/bin/aarch64-apple-darwin-nm
if [ $# -gt 0 ]; then addrs="$*"; else addrs=$(grep -oE '(lr|caller|PC=|LR=):? ?0xfffffff[0-9a-f]+' | grep -oE '0x[0-9a-f]+'); fi
"$NM" -n "$K" | python3 -c '
import bisect, sys
syms = []
for line in sys.stdin:
    p = line.split()
    # xnu code lives in __TEXT_EXEC, which nm types as s/S rather than t/T.
    if len(p) == 3 and p[1] in "tTsS":
        syms.append((int(p[0], 16), p[2]))
addrs = [int(a, 16) for a in sys.argv[1:]]
keys = [s[0] for s in syms]
for a in addrs:
    i = bisect.bisect_right(keys, a) - 1
    print(f"0x{a:x}  " + (f"{syms[i][1]}+0x{a - syms[i][0]:x}" if i >= 0 else "?"))
' $addrs
