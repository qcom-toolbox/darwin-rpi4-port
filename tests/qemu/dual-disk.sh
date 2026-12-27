#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# One drive with several systems, for American Pi(e)'s menu, without copying them: the first partition of each image
# becomes a partition of one virtual drive, joined by Linux's device mapper. Reading only; let QEMU keep the writes
# to itself (SNAPSHOT=on). As root, in the distribution that has the images; all WSL distributions see the drive.
#   bash tests/qemu/dual-disk.sh start IMAGE1 IMAGE2 [IMAGE3 [IMAGE4]]    prints the drive, /dev/dm-N
#   bash tests/qemu/dual-disk.sh stop
#   U2_DIR=/dev SD=dm-N SNAPSHOT=on BUNDLE=... bash tests/qemu/run-u2.sh
set -euo pipefail
NAME=pie-dual
stop() {
	[ -e "/dev/mapper/$NAME" ] || return 0
	local loops; loops=$(dmsetup deps -o devname "$NAME" | grep -oE 'loop[0-9]+' | sort -u)
	dmsetup remove --retry "$NAME"
	for l in $loops; do losetup -d "/dev/$l"; done
}
case ${1:-} in
stop) stop; exit ;;
start) shift ;;
*) sed -n '3,9s/^# \{0,1\}//p' "$0" >&2; exit 2 ;;
esac
[ $# -ge 2 ] && [ $# -le 4 ] || { echo "two to four images" >&2; exit 2; }
stop
mbr=$(mktemp /var/tmp/pie-dual-mbr.XXXXXX); loops=()       # the loop device keeps the file open
trap 'rm -f "$mbr"; for l in "${loops[@]}"; do losetup -d "$l"; done' EXIT     # not when all went well: emptied below
attach() { loops+=("$(losetup -r -f --show "$1")"); }
# The new partition table, and for each partition: its place on the drive, its length, its place in the image (in sectors).
plan=$(python3 -I - "$mbr" "$@" <<'PY'
import struct, sys
at, mbr = 2048, bytearray(2048 * 512)
for i, name in enumerate(sys.argv[2:]):
    with open(name, "rb") as f:
        head = f.read(512)
    kind, start, length = head[450], *struct.unpack("<II", head[454:462])
    if head[510:] != b"\x55\xaa" or not length:
        sys.exit(f"{name}: no first partition")
    if at + length >= 1 << 32:
        sys.exit("too large for a partition table of this kind")
    mbr[446 + 16 * i:462 + 16 * i] = struct.pack("<B3sB3sII", 0, b"\xfe\xff\xff", kind, b"\xfe\xff\xff", at, length)
    print(at, length, start)
    at += length
mbr[510:512] = b"\x55\xaa"
with open(sys.argv[1], "wb") as f:
    f.write(mbr)
print(at)
PY
)
attach "$mbr"; table="0 2048 linear ${loops[-1]} 0"
i=0; end=0
while read -r at length start; do
	if [ -z "$length" ]; then end=$at; break; fi
	i=$((i + 1))
	attach "${!i}"; table+=$'\n'"$at $length linear ${loops[-1]} $start"
done <<<"$plan"
size=2048; while [ $size -lt "$end" ]; do size=$((size * 2)); done      # QEMU's SD card wants a power of two
[ $size = "$end" ] || table+=$'\n'"$end $((size - end)) zero"
dmsetup create -r "$NAME" <<<"$table"
loops=()
drive=/dev/dm-$(dmsetup info -c --noheadings -o minor "$NAME" | tr -d ' ')
chmod a+r "$drive"
echo "$drive"
