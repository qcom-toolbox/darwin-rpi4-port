#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Tries fatput on the PC, on images made here with mtools (mformat, mcopy). Reads back with mtools and check.py.
set -euo pipefail
cd "$(dirname "$0")"
T=$(mktemp -d); I=$T/fat.img; n=0
ok() { n=$((n + 1)); echo "ok   $1"; }
gcc -O1 -g -Wall -fsanitize=address,undefined -o "$T/fatput" fatput.c
F=$T/fatput; export ASAN_OPTIONS=detect_leaks=0	# it ends right after its one job
for spc in 1 8 64; do
	rm -f "$I"; truncate -s $((spc == 1 ? 64 : spc == 8 ? 400 : 2600))M "$I"
	mformat -i "$I" -F -c $spc -v PIBOOT ::
	head -c 5000001 /dev/urandom >"$T/old"; head -c 9000000 /dev/urandom >"$T/bigger"; head -c 300 /dev/urandom >"$T/small"
	mmd -i "$I" ::/overlays
	mcopy -i "$I" "$T/small" ::/config.txt; mcopy -i "$I" "$T/old" ::/xnu-u3.bundle; mcopy -i "$I" "$T/bigger" ::/xnu-u3-m13.bundle
	mcopy -i "$I" "$T/old" ::/overlays/xnu-u3.bundle
	mdel -i "$I" ::/config.txt; mcopy -i "$I" "$T/small" ::/config.txt	# a hole, so the next file is in pieces
	"$F" "$I" | grep -q ' 5000001 xnu-u3.bundle$' && ok "$spc: list"
	"$F" "$I" get xnu-u3-m13.bundle | cmp - "$T/bigger" && ok "$spc: get"
	for new in bigger small old; do
		"$F" "$I" put xnu-u3.bundle <"$T/$new" >/dev/null
		mcopy -i "$I" -n ::/xnu-u3.bundle - | cmp - "$T/$new"
		mcopy -i "$I" -n ::/xnu-u3-m13.bundle - | cmp - "$T/bigger"; mcopy -i "$I" -n ::/config.txt - | cmp - "$T/small"
		mcopy -i "$I" -n ::/overlays/xnu-u3.bundle - | cmp - "$T/old"
		python3 -I check.py "$I" >"$T/check" || { cat "$T/check"; exit 1; }
		ok "$spc: put $new; $(cat "$T/check")"
	done
	sha256sum "$I" >"$T/before"
	if "$F" "$I" put nothere <"$T/old" 2>/dev/null; then exit 1; fi
	if "$F" "$I" put overlays <"$T/old" 2>/dev/null; then exit 1; fi
	if "$F" "$I" put config.txt </dev/null 2>/dev/null; then exit 1; fi
	sha256sum -c --quiet "$T/before"
	ok "$spc: refuses a missing name, a folder, no input; nothing changed"
	if [ $spc != 64 ]; then
		if head -c 1000M /dev/zero | "$F" "$I" put config.txt 2>/dev/null; then exit 1; fi
		sha256sum -c --quiet "$T/before"
		ok "$spc: refuses a file larger than the room; nothing changed"
	fi
done
rm -r "$T"
echo "fatput: PASS, $n checks"
