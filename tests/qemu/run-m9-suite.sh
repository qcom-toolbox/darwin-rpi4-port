#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M9 QEMU checks on out/m9.bundle + out/m9-sd.img (tests/qemu/mk-m9-sd.sh makes a fresh image):
#   1. write + clean shell exit, reboot, read back   2. write + "power cut" (no exit), reboot, read back
set -uo pipefail
cd "$(dirname "$0")/../.."
R=tests/qemu/run-raspi4b.sh
A=(-initrd out/m9.bundle -drive if=sd,format=raw,file=out/m9-sd.img -append pie_sdio=0)
fail=0
step() { # name expected seconds input
	if env INPUT="$4" INPUT_DELAY=40 INPUT_GAP=8 bash $R "$2" "$3" -- "${A[@]}" >/tmp/m9-$1.log 2>&1; then r=PASS; else r=FAIL; fail=1; fi
	echo "$1: $r ($(grep -c '^PASS' /tmp/m9-$1.log) pass, $(grep -c '^FAIL' /tmp/m9-$1.log) fail)"
}
step exit-boot1   tests/qemu/M9-boot1-expected.txt        90 tests/qemu/M9-boot1-input.txt
step exit-boot2   tests/qemu/M9-boot2-expected.txt        75 tests/qemu/M9-boot2-input.txt
step cut-boot1    tests/qemu/M9-nosync-boot1-expected.txt 100 tests/qemu/M9-nosync-boot1-input.txt
step cut-boot2    tests/qemu/M9-nosync-boot2-expected.txt 75 tests/qemu/M9-nosync-boot2-input.txt
[ $fail = 0 ] && echo "all M9 checks passed"
exit $fail
