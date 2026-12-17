#!/usr/bin/env bash
# Boot American Pi(e) + a bundle on QEMU's generic `virt` board (Cortex-A72, GICv2, PL011),
# which, unlike raspi4b, can have more than 2 GB of RAM: used to reproduce memory-size
# problems seen on the 8 GB Pi 4 (DEVLOG 2026-12-17).
#
#   tests/qemu/run-virt.sh MEM SECONDS BUNDLE [extra -append text]
# Output: tests/qemu/logs/virt-<UTC time>.log (also printed).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
QEMU=${QEMU:-$HOME/opt/qemu-v11.1.4/bin/qemu-system-aarch64}
MEM=${1:-2G}; SECS=${2:-30}; BUNDLE=${3:-$ROOT/out/m8.bundle}; APPEND=${4:-}
BIN=$ROOT/bootloader/american-pie/american-pie.bin
mkdir -p "$ROOT/tests/qemu/logs"
LOG=$ROOT/tests/qemu/logs/virt-$(date -u +%Y%m%dT%H%M%SZ).log
echo "# virt mem=$MEM bundle=$(basename "$BUNDLE") append='$APPEND'" >"$LOG"
timeout --foreground "$SECS" "$QEMU" -M virt,virtualization=on,gic-version=2 -cpu cortex-a72 -smp 4 -m "$MEM" \
	-display none -serial stdio -monitor none -kernel "$BIN" -initrd "$BUNDLE" \
	-append "$APPEND" </dev/null >>"$LOG" 2>&1 || true
cat "$LOG"
echo "---- log: ${LOG#"$ROOT"/}"
