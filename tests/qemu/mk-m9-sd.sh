#!/usr/bin/env bash
# M9 in QEMU: build the disk-root image (build/rootfs-m8.sh ROOT_ON=disk) and wrap it in a
# 128 MiB SD-card image: MBR, partition 1 of type 0xAF (-> Content "Apple_HFS") at 1 MiB.
#   wsl -d Ubuntu-26.04 -u root -- bash tests/qemu/mk-m9-sd.sh
# Output: out/m9-root.hfs, out/m9.bundle (no RAM disk), out/m9-sd.img
set -euo pipefail
REPO=$(cd "$(dirname "$0")/../.." && pwd)
ROOT_ON=disk IMG=$REPO/out/m9-root.hfs BUNDLE=$REPO/out/m9.bundle MANIFEST=$REPO/out/m9-root.manifest \
	LABEL=M9Root SIZE=${SIZE:-64M} bash "$REPO/build/rootfs-m8.sh" | tail -3
SD=$REPO/out/m9-sd.img
rm -f "$SD"
truncate -s 128M "$SD"
size=$(stat -c %s "$REPO/out/m9-root.hfs")
printf 'label: dos\nstart=2048, size=%d, type=af\n' $((size / 512)) | sfdisk -q "$SD"
dd if="$REPO/out/m9-root.hfs" of="$SD" bs=1M seek=1 conv=notrunc status=none
sfdisk -l "$SD" | tail -2
sha256sum "$SD"
