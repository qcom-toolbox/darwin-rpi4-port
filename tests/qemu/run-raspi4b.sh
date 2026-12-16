#!/usr/bin/env bash
# Boot American Pi(e) on QEMU's raspi4b and check its UART output.
#
#   tests/qemu/run-raspi4b.sh [expected-file] [seconds] [-- extra qemu args]
#
# QEMU's raspi4b is a development aid only: it is not M1 acceptance (that is the
# real Pi 4 over serial). It models the A72s, GIC-400, PL011 and spin-table SMP,
# but not PCIe, GENET or V3D, and its FDT describes only the first RAM bank.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
QEMU=${QEMU:-$HOME/opt/qemu-v11.1.4/bin/qemu-system-aarch64}
BIN=$ROOT/bootloader/american-pie/american-pie.bin
DTB=$ROOT/tests/qemu/dtb/bcm2711-rpi-4-b.dtb
EXPECTED=${1:-$ROOT/tests/qemu/M1-expected.txt}
SECONDS_TO_RUN=${2:-5}
shift $(( $# > 2 ? 2 : $# ))
[ "${1:-}" = "--" ] && shift

LOGDIR=$ROOT/tests/qemu/logs
mkdir -p "$LOGDIR"
LOG=$LOGDIR/raspi4b-$(date -u +%Y%m%dT%H%M%SZ).log

[ -x "$QEMU" ] || { echo "no QEMU at $QEMU (run build/qemu.sh)" >&2; exit 2; }
[ -f "$BIN" ]  || { echo "no $BIN (run make in bootloader/american-pie)" >&2; exit 2; }
[ -f "$DTB" ]  || { echo "no $DTB (run tests/qemu/fetch-dtb.sh)" >&2; exit 2; }

echo "# $("$QEMU" --version | head -1)" >"$LOG"
echo "# american-pie.bin sha256 $(sha256sum "$BIN" | cut -d' ' -f1)" >>"$LOG"
echo "# dtb sha256 $(sha256sum "$DTB" | cut -d' ' -f1)" >>"$LOG"

# timeout stops QEMU; exit status 124 is the normal end of a run.
timeout --foreground "$SECONDS_TO_RUN" "$QEMU" -M raspi4b -display none -serial stdio -monitor none \
    -kernel "$BIN" -dtb "$DTB" "$@" </dev/null >>"$LOG" 2>&1 || true

sed -n '4,$p' "$LOG"
echo "---- log: ${LOG#"$ROOT"/}"

fail=0
while IFS= read -r line; do
	case "$line" in ''|'#'*) continue ;; esac
	if grep -qF -- "$line" "$LOG"; then echo "PASS: $line"; else echo "FAIL: $line"; fail=1; fi
done <"$EXPECTED"
exit $fail
