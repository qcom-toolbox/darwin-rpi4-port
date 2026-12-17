#!/usr/bin/env bash
# Run every M8 QEMU check against out/m8.bundle, one cold boot each, and summarise.
#   tests/qemu/run-m8-suite.sh            (in the WSL distro with QEMU)
set -uo pipefail
cd "$(dirname "$0")/../.."
R=tests/qemu/run-raspi4b.sh
B=out/m8.bundle
declare -A result
run() { # name, then env assignments and run-raspi4b args
	local name=$1; shift
	if env "$@" >/tmp/m8-suite-$name.log 2>&1; then result[$name]=PASS; else result[$name]=FAIL; fi
	echo "$name: ${result[$name]} ($(grep -c '^PASS' /tmp/m8-suite-$name.log) pass, $(grep -c '^FAIL' /tmp/m8-suite-$name.log) fail; $(grep -o 'tests/qemu/logs/[^ ]*' /tmp/m8-suite-$name.log))"
}
run M8rw INPUT=tests/qemu/M8rw-input.txt INPUT_DELAY=35 INPUT_GAP=8 bash $R tests/qemu/M8rw-expected.txt 110 -- -initrd $B
run M8a  bash $R tests/qemu/M8a-expected.txt 45 -- -initrd $B
run M8b  INPUT=tests/qemu/M8b-input.txt INPUT_DELAY=35 INPUT_GAP=6 bash $R tests/qemu/M8b-expected.txt 100 -- -initrd $B
run M8c  INPUT=tests/qemu/M8c-input.txt INPUT_DELAY=35 INPUT_GAP=8 bash $R tests/qemu/M8c-expected.txt 140 -- -initrd $B
for k in "${!result[@]}"; do [ "${result[$k]}" = PASS ] || exit 1; done
echo "all M8 checks passed"
