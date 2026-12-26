#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Boot American Pi(e) on QEMU's raspi4b and check its UART output.
#
#   tests/qemu/run-raspi4b.sh [expected-file] [seconds] [-- extra qemu args]
#   INPUT=lines.txt INPUT_DELAY=20 tests/qemu/run-raspi4b.sh ...   # also type into the UART
#
# QEMU's raspi4b is a development aid only: it is not M1 acceptance (that is the
# real Pi 4 over serial). It models the A72s, GIC-400, PL011 and spin-table SMP,
# but not PCIe, GENET or V3D, and its FDT describes only the first RAM bank.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
Q=$HOME/opt/qemu-v11.1.4/bin/qemu-system-aarch64
# The -pi4 build's A72 has no crypto instructions, like the BCM2711 (build/qemu.sh).
[ -x "$Q-pi4" ] && Q=$Q-pi4
QEMU=${QEMU:-$Q}
BIN=$ROOT/bootloader/american-pie/american-pie.bin
DTB=${DTB:-$ROOT/tests/qemu/dtb/bcm2711-rpi-4-b.dtb}   # DTB=...-disable-bt.dtb: the tree real hardware gets
EXPECTED=${1:-$ROOT/tests/qemu/M1-expected.txt}
SECONDS_TO_RUN=${2:-5}
shift $(( $# > 2 ? 2 : $# ))
[ "${1:-}" = "--" ] && shift

LOGDIR=$ROOT/tests/qemu/logs
mkdir -p "$LOGDIR"
LOG=$LOGDIR/raspi4b-$(date -u +%Y%m%dT%H%M%SZ)-$$.log

[ -x "$QEMU" ] || { echo "no QEMU at $QEMU (run build/qemu.sh)" >&2; exit 2; }
[ -f "$BIN" ]  || { echo "no $BIN (run make in bootloader/american-pie)" >&2; exit 2; }
[ -f "$DTB" ]  || { echo "no $DTB (run tests/qemu/fetch-dtb.sh)" >&2; exit 2; }

echo "# $("$QEMU" --version | head -1), $(basename "$QEMU")" >"$LOG"
echo "# american-pie.bin sha256 $(sha256sum "$BIN" | cut -d' ' -f1)" >>"$LOG"
echo "# dtb $(basename "$DTB")"  >>"$LOG"
echo "# dtb sha256 $(sha256sum "$DTB" | cut -d' ' -f1)" >>"$LOG"

# Console input (optional): INPUT=file sends its lines to the UART, each followed by
# a carriage return (Enter on a serial terminal), INPUT_GAP (default 1) seconds apart, starting
# INPUT_DELAY seconds after boot.
#
# INPUT_WAIT=regex: instead, send each line when the prompt (regex) has appeared once more, at most
# INPUT_GAP (then default 60) seconds after the line before, and end the run after the last one's prompt, or when
# INPUT_END=regex has appeared after it ("CPU halted": a shutdown is finished).
prompts() { tr -d '\r' <"$LOG" | grep -aoE -- "$INPUT_WAIT" | wc -l; }
await() {   # await COUNT SECONDS: until more than COUNT prompts have appeared
	local t=0
	while [ "$(prompts)" -le "$1" ] && [ "$t" -lt "$2" ]; do sleep 1; t=$((t + 1)); done
	sleep 1
}
feed_prompted() {
	local n=0
	await 0 "$SECONDS_TO_RUN"
	while IFS= read -r line || [ -n "$line" ]; do
		case "$line" in '#'*) continue ;; esac
		n=$(prompts)
		printf '%s\r' "$line"
		await "$n" "${INPUT_GAP:-60}"
	done <"$INPUT"
	if [ -n "${INPUT_END:-}" ]; then n=0; while ! grep -aqE -- "$INPUT_END" "$LOG" && [ $n -lt 120 ]; do sleep 1; n=$((n + 1)); done; sleep 2; fi
	pkill -f -- "-name $(basename "$FIFO") " || true
	sleep "$SECONDS_TO_RUN"
}
feed() {
	if [ -n "${INPUT_WAIT:-}" ] && [ -n "${INPUT:-}" ]; then feed_prompted; return; fi
	if [ -n "${INPUT:-}" ]; then
		sleep "${INPUT_DELAY:-20}"
		while IFS= read -r line || [ -n "$line" ]; do
			case "$line" in '#'*) continue ;; esac
			printf '%s\r' "$line"
			sleep "${INPUT_GAP:-1}"
		done <"$INPUT"
	fi
	sleep "$SECONDS_TO_RUN"   # keep QEMU's stdin open; killed as soon as QEMU ends
}
[ -z "${INPUT:-}" ] || echo "# input $INPUT after ${INPUT_DELAY:-20} s" >>"$LOG"

# All WSL distributions share one memory, with whatever else is being built there. So: no start when little is left, this
# QEMU is the first thing the kernel ends when it runs out (oom_score_adj), and it stops itself before that.
avail() { awk '/^MemAvailable/ {print int($2 / 1024)}' /proc/meminfo; }
[ "$(avail)" -ge "${MEM_START:-4000}" ] || { echo "only $(avail) MB of memory left, not starting (MEM_START)" >&2; exit 2; }

# QEMU reads the UART input from a FIFO that feed() writes. Unlike a pipeline, this lets the
# run end when QEMU ends (timeout), instead of waiting for feed() to finish its sleeps.
FIFO=$(mktemp -u /tmp/raspi4b-in.XXXXXX)
mkfifo "$FIFO"
feed >"$FIFO" &
FEED=$!
while sleep 2; do
	[ "$(avail)" -ge "${MEM_STOP:-2000}" ] && continue
	echo "# stopped: only $(avail) MB of memory left (MEM_STOP)" >>"$LOG"; pkill -f -- "-name $(basename "$FIFO") " || true; break
done &
GUARD=$!
# timeout stops QEMU; exit status 124 is the normal end of a run.
echo 1000 2>/dev/null >"/proc/$BASHPID/oom_score_adj" || true
timeout --foreground "$SECONDS_TO_RUN" "$QEMU" -name "$(basename "$FIFO")" -M raspi4b -display none -serial stdio -monitor none \
    -kernel "$BIN" -dtb "$DTB" "$@" <"$FIFO" >>"$LOG" 2>&1 || true
pkill -P "$FEED" 2>/dev/null || true
kill "$FEED" 2>/dev/null || true
wait "$FEED" 2>/dev/null || true
kill "$GUARD" 2>/dev/null || true
rm -f "$FIFO"

grep -v '^# ' "$LOG" || true
echo "---- log: ${LOG#"$ROOT"/}"

fail=0
while IFS= read -r line; do
	case "$line" in ''|'#'*) continue ;; esac
	if grep -qF -- "$line" "$LOG"; then echo "PASS: $line"; else echo "FAIL: $line"; fail=1; fi
done <"$EXPECTED"
exit $fail
