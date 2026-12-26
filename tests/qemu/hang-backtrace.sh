#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Where is a silent kernel stuck? Boot on QEMU virt, wait, then read CPU 0's registers and
# walk its frame-pointer chain through the QEMU monitor, and print the raw addresses
# (symbolize them with tools/symbolize.sh in the Ubuntu-26.04 distro).
#   tests/qemu/hang-backtrace.sh MEM WAIT_SECONDS [bundle]
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
QEMU=${QEMU:-$HOME/opt/qemu-v11.1.4/bin/qemu-system-aarch64}
MEM=${1:-8G}; WAIT=${2:-25}; BUNDLE=${3:-$ROOT/out/m8.bundle}
SOCK=$(mktemp -u /tmp/qmon.XXXXXX)
"$QEMU" -M virt,virtualization=on,gic-version=2 -cpu cortex-a72 -smp 4 -m "$MEM" -display none \
	-serial file:/tmp/hang-serial.log -monitor "unix:$SOCK,server,nowait" \
	-kernel "$ROOT/bootloader/american-pie/american-pie.bin" -initrd "$BUNDLE" </dev/null &
pid=$!
trap 'kill $pid 2>/dev/null || true; rm -f "$SOCK"' EXIT
sleep "$WAIT"
hmp() { python3 - "$SOCK" "$1" <<'EOF'
import socket, sys, time
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1]); time.sleep(0.3); s.recv(65536)
s.sendall((sys.argv[2] + "\n").encode()); time.sleep(0.5)
out = b""
s.settimeout(0.5)
try:
    while True:
        d = s.recv(65536)
        if not d: break
        out += d
except Exception: pass
print(out.decode(errors="replace"))
EOF
}
hmp "stop" >/dev/null
regs=$(hmp "info registers")
echo "$regs" | grep -E 'PC=|X29=|X30=|PSTATE|SP_EL1|FAR|ESR' | head -8
pc=$(echo "$regs" | grep -oE 'PC=[0-9a-f]+' | head -1 | cut -d= -f2)
fp=$(echo "$regs" | grep -oE 'X29=[0-9a-f]+' | head -1 | cut -d= -f2)
lr=$(echo "$regs" | grep -oE 'X30=[0-9a-f]+' | head -1 | cut -d= -f2)
echo "pc: 0x$pc"; echo "lr: 0x$lr"
for i in $(seq 1 24); do
	[ -n "$fp" ] && [ "$fp" != "0000000000000000" ] || break
	# HMP prints "<addr>: 0x<qword> 0x<qword>" (the address without 0x).
	line=$(hmp "x /2gx 0x$fp" | grep -oE '[0-9a-f]+: 0x[0-9a-f]+ 0x[0-9a-f]+' | head -1)
	[ -n "$line" ] || { echo "(frame walk stopped at fp 0x$fp)"; break; }
	next=$(echo "$line" | awk '{print $2}'); ret=$(echo "$line" | awk '{print $3}')
	echo "lr: $ret"
	fp=${next#0x}
done
echo "--- serial output:"; cat /tmp/hang-serial.log | tail -5
