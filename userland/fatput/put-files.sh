#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# On the Pi, as root: replaces files of the boot partition with those next to this script.
#   put-files.sh            checks only: every new file arrived whole, every old one is what LIST expects
#   put-files.sh write      then writes them in the order of LIST, each read back; stops at the first difference
# LIST: lines "NAME SHA256-NOW SHA256-NEW". A file that is new already is left alone, so it can be run again.
# DEVICE is for the rehearsal on the PC, on a FAT32 image.
cd "$(dirname "$0")" || exit 1
D=${DEVICE:-/dev/rdisk0s1}
sum() { /usr/bin/shasum -a 256 | /usr/bin/cut -c1-64; }
stop() { echo "STOP: $1"; exit 1; }
[ -s LIST ] || stop "no LIST"
[ -x fatput ] || chmod 755 fatput || stop "no fatput"             # a copy from Windows loses the mark
while read -r n old new; do
	[ "$(sum <"$n")" = "$new" ] || stop "$n did not arrive whole"
	now=$(./fatput "$D" get "$n" | sum)
	case $now in
	"$new") echo "ok   $n is there already" ;;
	"$old") echo "ok   $n is the expected old one" ;;
	*) stop "$n on the boot partition is another one: $now" ;;
	esac
done <LIST
[ "$1" = write ] || { echo "CHECKED, nothing written"; exit 0; }
while read -r n old new; do
	[ "$(./fatput "$D" get "$n" | sum)" != "$new" ] || continue
	./fatput "$D" put "$n" <"$n" || stop "$n"
	[ "$(./fatput "$D" get "$n" | sum)" = "$new" ] || stop "$n is not what was written"
	echo "ok   $n written and read back"
done <LIST
/bin/sync
echo "BOOT FILES WRITTEN"
