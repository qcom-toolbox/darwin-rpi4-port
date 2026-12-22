#!/usr/bin/env bash
# M12 U3 for the real Pi, from the image of tests/qemu/mk-u3-sd.sh and U2's three-partition card
# (tests/qemu/mk-u2-sd.sh PI=1): u3-hw.bundle, pi4-sd.img (the drive's four-partition layout for QEMU)
# and the root image for build/add-u2-partition.ps1.
set -euo pipefail
REPO=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${OUT:-/root/build/u2} MB=${MB:-8000}
PIROOT=${PIROOT:-/mnt/d/darwin-rpi4-work/macos-26.5/u3-root.hfs}
P4=9073                                   # MiB: 1 + 1024 (PIBOOT) + 2048 (M9 root) + 6000 (U2 root)
python3 "$REPO/bootloader/american-pie/mkbundle.py" -o "$OUT/u3-hw.bundle" \
	-k "$REPO/out/xnu/kernel.development.bcm2711" -a "debug=0x8 serial=3 -v -s rd=disk0s4" >/dev/null
cp "$OUT/u3-hw.bundle" "$REPO/out/u3-hw.bundle"
S=$OUT/pi4-sd.img
rm -f "$S"; cp --sparse=always "$OUT/pi-sd.img" "$S"; truncate -s 32G "$S"
printf 'start=%d, size=%d, type=af\n' $((P4 * 2048)) $((MB * 2048)) | sfdisk -q --append "$S"
dd if="$OUT/u3-sd.img" of="$S" bs=1M skip=1 seek=$P4 count="$MB" conv=notrunc,sparse status=none &
dd if="$OUT/u3-sd.img" of="$PIROOT" bs=1M skip=1 count="$MB" status=none &
wait
sfdisk -l "$S" | tail -4
sha256sum "$PIROOT" | cut -c1-64 >"$OUT/u3-root.sha256" & wait
a=$(dd if="$S" bs=1M skip=$P4 count="$MB" status=none | sha256sum | cut -c1-64)
[ "$a" = "$(cat "$OUT/u3-root.sha256")" ] || { echo "the two copies differ" >&2; exit 1; }
echo "root image $a"; ls -la "$PIROOT"; chmod a+r "$S" "$OUT/u3-hw.bundle"
