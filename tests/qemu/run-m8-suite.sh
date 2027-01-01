#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Run every M8 QEMU check against out/m8.bundle, one cold boot each, and summarise.
#   [BUNDLE=out/other.bundle] tests/qemu/run-m8-suite.sh            (in the WSL distro with QEMU)
set -uo pipefail
cd "$(dirname "$0")/../.."
R=tests/qemu/run-raspi4b.sh
B=${BUNDLE:-out/m8.bundle}
# The four tests are independent (own QEMU, FIFO and log; the bundle is only read): run together, or in pairs when
# there is not enough memory for four (WSL shares it with everything else, see run-raspi4b.sh).
PAIRS=; [ "$(awk '/^MemAvailable/ {print int($2 / 1024)}' /proc/meminfo)" -ge 11000 ] || PAIRS=1
rm -f /tmp/m8-suite-*.result
run() { # name, then env assignments and run-raspi4b args
	local name=$1; shift
	local r=FAIL
	if env "$@" >/tmp/m8-suite-$name.log 2>&1; then r=PASS; fi
	echo $r >/tmp/m8-suite-$name.result
	echo "$name: $r ($(grep -c '^PASS' /tmp/m8-suite-$name.log) pass, $(grep -c '^FAIL' /tmp/m8-suite-$name.log) fail; $(grep -o 'tests/qemu/logs/[^ ]*' /tmp/m8-suite-$name.log))"
}
run M8rw INPUT=tests/qemu/M8rw-input.txt INPUT_DELAY=35 INPUT_GAP=8 bash $R tests/qemu/M8rw-expected.txt 110 -- -initrd $B &
run M8a  bash $R tests/qemu/M8a-expected.txt 45 -- -initrd $B &
[ -z "$PAIRS" ] || wait
run M8b  INPUT=tests/qemu/M8b-input.txt INPUT_DELAY=35 INPUT_GAP=6 bash $R tests/qemu/M8b-expected.txt 100 -- -initrd $B &
run M8c  INPUT=tests/qemu/M8c-input.txt INPUT_DELAY=35 INPUT_GAP=8 bash $R tests/qemu/M8c-expected.txt 140 -- -initrd $B &
wait
for k in M8rw M8a M8b M8c; do [ "$(cat /tmp/m8-suite-$k.result)" = PASS ] || exit 1; done
echo "all M8 checks passed"
