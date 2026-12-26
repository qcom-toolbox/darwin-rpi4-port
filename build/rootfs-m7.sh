#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M7: an HFS+ RAM-disk root holding only /sbin/launchd (userland/m7-init) and /dev,
# packed with the BCM2711 kernel into an American Pi(e) bundle with rd=md0.
#
#   wsl -d Ubuntu-26.04 -u root -- bash build/rootfs-m7.sh
#
# Needs: build/darwin-toolchain.sh, build/hfs-tools.sh, build/xnu-bcm2711.sh.
# Output: out/m7-root.hfs, out/m7.bundle
set -euo pipefail

REPO=$(cd "$(dirname "$0")/.." && pwd)
HFSPLUS=${HFSPLUS:-/root/opt/libdmg-hfsplus/bin/hfsplus}
KERNEL=$REPO/out/xnu/kernel.development.bcm2711
IMG=$REPO/out/m7-root.hfs
BUNDLE=$REPO/out/m7.bundle
BOOTARGS=${BOOTARGS:-"rd=md0 debug=0x8 serial=3 -v"}

[ -f "$KERNEL" ] || { echo "no $KERNEL (run build/xnu-bcm2711.sh)" >&2; exit 1; }
make -C "$REPO/userland/m7-init" >/dev/null

mkdir -p "$REPO/out"
rm -f "$IMG"
truncate -s 8M "$IMG"
mkfs.hfsplus -v M7Root "$IMG" >/dev/null
"$HFSPLUS" "$IMG" mkdir /sbin
"$HFSPLUS" "$IMG" mkdir /dev
"$HFSPLUS" "$IMG" add "$REPO/userland/m7-init/launchd" /sbin/launchd
"$HFSPLUS" "$IMG" chmod 755 /sbin/launchd
"$HFSPLUS" "$IMG" ls /
"$HFSPLUS" "$IMG" ls /sbin

python3 "$REPO/bootloader/american-pie/mkbundle.py" -o "$BUNDLE" -k "$KERNEL" -r "$IMG" -a "$BOOTARGS"
ls -l "$IMG" "$BUNDLE"
sha256sum "$IMG" "$BUNDLE"
