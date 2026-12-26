#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M12 U3 for the real Pi, from the image of tests/qemu/mk-u3-sd.sh and U2's three-partition card
# (tests/qemu/mk-u2-sd.sh PI=1): u3-hw.bundle, pi4-sd.img (the drive's four-partition layout for QEMU)
# and the root image for build/add-u2-partition.ps1.
#   FULL=1: the same for the normal boot, from u3-full.img. The bundle for it is u3-full-hw.bundle;
#   u3-hw.bundle (single-user mode) works on that root too.
#   GUI=1: the same with XNU's GUI (M13), from u3-gui.img: u3-gui-hw.bundle and the root image. With SDIMG=1
#   also pi4-gui-sd.img; it takes 28 GB more, and the drive's layout is tested with the text system anyway.
#   FBSIZE=1920,1080: another screen size for the GUI (default 1280,720; the CPU draws every pixel).
set -euo pipefail
REPO=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${OUT:-/root/build/u2}
S=$OUT/pi4-sd.img CARD=32G
if [ -n "${GUI:-}" ]; then MB=${MB:-28000} SRC=u3-gui.img N=u3-gui-root S=$OUT/pi4-gui-sd.img CARD=64G; [ -n "${SDIMG:-}" ] || S=
elif [ -n "${FULL:-}" ]; then MB=${MB:-12000} SRC=u3-full.img N=u3-full-root; else MB=${MB:-8000} SRC=u3-sd.img N=u3-root; fi
[ ! -f "$REPO/build/local.env" ] || . "$REPO/build/local.env"
PIE_WORK=${PIE_WORK:-$REPO/out/work}; mkdir -p "$PIE_WORK/macos-26.5"
PIROOT=${PIROOT:-$PIE_WORK/macos-26.5/$N.hfs}
P4=9073                                   # MiB: 1 + 1024 (PIBOOT) + 2048 (M9 root) + 6000 (U2 root)
python3 "$REPO/bootloader/american-pie/mkbundle.py" -o "$OUT/u3-hw.bundle" \
	-k "$REPO/out/xnu/kernel.development.bcm2711" -a "debug=0x8 serial=3 -v -s rd=disk0s4" >/dev/null
cp "$OUT/u3-hw.bundle" "$REPO/out/u3-hw.bundle"
python3 "$REPO/bootloader/american-pie/mkbundle.py" -o "$OUT/u3-full-hw.bundle" \
	-k "$REPO/out/xnu/kernel.development.bcm2711" -a "debug=0x8 serial=3 -v panic_on_crash_disabled=1 rd=disk0s4" >/dev/null
cp "$OUT/u3-full-hw.bundle" "$REPO/out/u3-full-hw.bundle"
python3 "$REPO/bootloader/american-pie/mkbundle.py" -o "$OUT/u3-gui-hw.bundle" \
	-k "$REPO/out/xnu/kernel.development.bcm2711" -a "debug=0x8 serial=3 -v panic_on_crash_disabled=1 macgfx=1 pieboot.fbsize=${FBSIZE:-1280,720} rd=disk0s4" >/dev/null
cp "$OUT/u3-gui-hw.bundle" "$REPO/out/u3-gui-hw.bundle"
if [ -n "$S" ]; then
	rm -f "$S"; cp --sparse=always "$OUT/pi-sd.img" "$S"; truncate -s $CARD "$S"
	printf 'start=%d, size=%d, type=af\n' $((P4 * 2048)) $((MB * 2048)) | sfdisk -q --append "$S"
	FIRST=$S SKIP=$P4                 # what the copy for the drive is compared with
else
	FIRST=$OUT/$SRC SKIP=1
fi
# Each copy must end without an error (a bare "wait" would hide it), and is read back.
[ -z "$S" ] || dd if="$OUT/$SRC" of="$S" bs=1M skip=1 seek=$P4 count="$MB" conv=notrunc,sparse status=none & A=$!
# Small blocks and less page cache: with fragmented memory WSL's /mnt/d fails with "Cannot allocate memory".
# If it fails all the same: let Windows write the file, from Git Bash (2 minutes instead of 10), and compare the hashes:
#   MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-26.04 -u root -- dd if=$OUT/$SRC bs=1M skip=1 count=$MB status=none >/d/...
dd if="$OUT/$SRC" of="$PIROOT" bs=64k skip=16 count=$((MB * 16)) status=none & B=$!
wait $A; wait $B
[ -z "$S" ] || sfdisk -l "$S" | tail -4
dd if="$PIROOT" bs=64k status=none | sha256sum | cut -c1-64 >"$OUT/$N.sha256" & B=$!
a=$(dd if="$FIRST" bs=1M skip="$SKIP" count="$MB" status=none | sha256sum | cut -c1-64); wait $B
[ "$a" = "$(cat "$OUT/$N.sha256")" ] || { echo "the two copies differ" >&2; exit 1; }
echo "root image $a"; ls -la "$PIROOT"; chmod a+r $S "$OUT"/u3-{hw,full-hw,gui-hw}.bundle
