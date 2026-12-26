#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Boot American Pi(e) + a bundle on QEMU's generic `virt` board (Cortex-A72, GICv2, PL011),
# which, unlike raspi4b, can have more than 2 GB of RAM and a virtio-net card: used to
# reproduce memory-size problems (DEVLOG 2026-12-17) and to smoke-test the network stack (M10).
#
#   tests/qemu/run-virt.sh MEM SECONDS BUNDLE [append] [expected-file] [-- extra qemu args]
#   NET=1 adds a virtio-net card on QEMU user networking (DHCP; gateway 10.0.2.2).
#   INPUT=file [INPUT_DELAY=s] [INPUT_GAP=s] types its lines into the console (as run-raspi4b.sh).
#   CPU=model (default cortex-a72); M12 U1b uses CPU=max,sve=off,sme=off,pauth=off as the reference.
# Output: tests/qemu/logs/virt-<UTC time>.log (also printed); exit 1 if an expected line is missing.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
QEMU=${QEMU:-$HOME/opt/qemu-v11.1.4/bin/qemu-system-aarch64}
MEM=${1:-2G}; SECS=${2:-30}; BUNDLE=${3:-$ROOT/out/m8.bundle}; APPEND=${4:-}; EXPECTED=${5:-}
shift $(( $# > 5 ? 5 : $# ))
[ "${1:-}" = "--" ] && shift
BIN=$ROOT/bootloader/american-pie/american-pie.bin
mkdir -p "$ROOT/tests/qemu/logs"
LOG=$ROOT/tests/qemu/logs/virt-$(date -u +%Y%m%dT%H%M%SZ).log
echo "# virt mem=$MEM bundle=$(basename "$BUNDLE") append='$APPEND' net=${NET:-0}" >"$LOG"
NETARGS=()
# PIEEthernet's VirtioMMIONet needs modern (version 2) virtio-mmio, not QEMU's legacy default.
[ "${NET:-0}" = 1 ] && NETARGS=(-global virtio-mmio.force-legacy=false -netdev user,id=n0 -device virtio-net-device,netdev=n0)

feed() {
	if [ -n "${INPUT:-}" ]; then
		sleep "${INPUT_DELAY:-20}"
		while IFS= read -r line || [ -n "$line" ]; do
			case "$line" in '#'*) continue ;; esac
			printf '%s\r' "$line"
			sleep "${INPUT_GAP:-1}"
		done <"$INPUT"
	fi
	sleep "$SECS"
}
FIFO=$(mktemp -u /tmp/virt-in.XXXXXX)
mkfifo "$FIFO"
feed >"$FIFO" &
FEED=$!
timeout --foreground "$SECS" "$QEMU" -M virt,virtualization=on,gic-version=2 -cpu "${CPU:-cortex-a72}" -smp 4 -m "$MEM" \
	-display none -serial stdio -monitor none -kernel "$BIN" -initrd "$BUNDLE" \
	-append "$APPEND" "${NETARGS[@]}" "$@" <"$FIFO" >>"$LOG" 2>&1 || true
pkill -P "$FEED" 2>/dev/null || true; kill "$FEED" 2>/dev/null || true; wait "$FEED" 2>/dev/null || true
rm -f "$FIFO"
grep -v '^# ' "$LOG" || true
echo "---- log: ${LOG#"$ROOT"/}"
fail=0
if [ -n "$EXPECTED" ]; then
	while IFS= read -r line; do
		case "$line" in ''|'#'*) continue ;; esac
		if grep -qF -- "$line" "$LOG"; then echo "PASS: $line"; else echo "FAIL: $line"; fail=1; fi
	done <"$EXPECTED"
fi
exit $fail
