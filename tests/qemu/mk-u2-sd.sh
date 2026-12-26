#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M12 U2 in QEMU: an 8 GB SD card whose HFS+ root holds our static PID 1 (userland/m8-init, U2
# flavour) and, from the OWNER'S OWN XNU 26.5 (25F71) image, dyld, the arm64e shared cache and
# a few programs that need only libSystem. No Blueberry Pie library is on it.
#   wsl -d Ubuntu-26.04 -u root -- bash tests/qemu/mk-u2-sd.sh
# Apple's files and the image stay outside the repository (OUT, in WSL). QEMU runs in the other WSL
# distro (tests/qemu/run-u2.sh), which sees OUT through tests/qemu/u2-share.sh.
set -euo pipefail
REPO=$(cd "$(dirname "$0")/../.." && pwd)
OS=${OS:-/root/build/m12/os265}            # 7z x of the OS image: usr/lib/dyld, bin/..., usr/bin/...
DSC=${DSC:-/root/build/m12/dsc265/System/Library/dyld}
OUT=${OUT:-/root/build/u2}
HFSPLUS=${HFSPLUS:-/root/opt/libdmg-hfsplus/bin/hfsplus}
CACHE=${CACHE:-/System/Cryptexes/OS/System/Library/dyld}   # where XNU 13+ has it (a cryptex graft); 12: /System/Library/dyld
mkdir -p "$OUT"
make -s -C "$REPO/userland/m8-init" launchd-u2

IMG=$OUT/root.hfs SD=$OUT/sd.img
rm -f "$IMG" "$SD"
truncate -s 6000M "$IMG"        # the cache files are 5.6 GB; also the size of the Pi's partition 3
mkfs.hfsplus -v U2Root "$IMG" >/dev/null
for d in /bin /sbin /dev /tmp /etc /usr /usr/bin /usr/lib /var /private /System /System/Library \
	/System/Cryptexes /System/Cryptexes/OS /System/Cryptexes/OS/System \
	/System/Cryptexes/OS/System/Library $CACHE; do "$HFSPLUS" "$IMG" mkdir "$d"; done
add() { "$HFSPLUS" "$IMG" add "$1" "$2"; "$HFSPLUS" "$IMG" chmod "$3" "$2"; }
add "$REPO/userland/m8-init/launchd-u2" /sbin/launchd 755
add "$OS/usr/lib/dyld" /usr/lib/dyld 755
for p in usr/bin/true bin/echo usr/bin/uname bin/ls; do add "$OS/$p" "/$p" 755; done
for f in "$DSC"/dyld_shared_cache_arm64e*; do
	case "$f" in *:*|*.map|*.atlas) continue ;; esac
	add "$f" "$CACHE/${f##*/}" 644
done
"$HFSPLUS" "$IMG" ls "$CACHE"
python3 "$REPO/tools/hfs_restrict.py" "$IMG" dyld_shared_cache_arm64e     # SIP flag, as on XNU

truncate -s 8G "$SD"
printf 'label: dos\nstart=2048, size=%d, type=af\n' $(($(stat -c %s "$IMG") / 512)) | sfdisk -q "$SD"
dd if="$IMG" of="$SD" bs=1M seek=1 conv=notrunc,sparse status=none
python3 "$REPO/bootloader/american-pie/mkbundle.py" -o "$OUT/u2.bundle" \
	-k "$REPO/out/xnu/kernel.development.bcm2711" -a "${BOOTARGS:-debug=0x8 serial=3 -v}"
chmod a+r "$SD" "$OUT/u2.bundle"

# PI=1: also the real Pi's version. Bundle u2-hw.bundle roots on partition 3 of the USB drive
# (disk0s3: disk0 as long as no SD card is in the Pi), and pi-sd.img is a card with the drive's exact
# layout (1 GiB boot partition, the 2 GiB M9 root, then this root) to test that choice in QEMU.
if [ -n "${PI:-}" ]; then
	python3 "$REPO/bootloader/american-pie/mkbundle.py" -o "$OUT/u2-hw.bundle" \
		-k "$REPO/out/xnu/kernel.development.bcm2711" -a "debug=0x8 serial=3 -v rd=disk0s3"
	M9=${M9:-$REPO/out/m9-hw-root.hfs}
	PSD=$OUT/pi-sd.img; rm -f "$PSD"; truncate -s 16G "$PSD"
	printf 'label: dos\nstart=2048, size=2097152, type=c\nstart=2099200, size=4194304, type=af\nstart=6293504, size=%d, type=af\n' \
		$(($(stat -c %s "$IMG") / 512)) | sfdisk -q "$PSD"
	dd if="$M9" of="$PSD" bs=1M seek=1025 conv=notrunc,sparse status=none
	dd if="$IMG" of="$PSD" bs=1M seek=3073 conv=notrunc,sparse status=none
	sfdisk -l "$PSD" | tail -3
	chmod a+r "$PSD" "$OUT/u2-hw.bundle"
fi
ls -las "$OUT"
fsck.hfsplus -n "$IMG" 2>&1 | tail -3
