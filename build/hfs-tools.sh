#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Host tools to make HFS+ RAM-disk roots without mounting them (WSL's kernel has no hfsplus):
#   mkfs.hfsplus  from Ubuntu's hfsprogs package (Apple's newfs_hfs port)
#   hfsplus       from mozilla/libdmg-hfsplus, built from source at a pinned commit
#                 (adds files, directories and modes to an image file)
#
#   wsl -d Ubuntu-26.04 -u root -- bash build/hfs-tools.sh
set -euo pipefail

DMG_COMMIT=fa1f1561cad074f5bd75811d3914a4d6191679e1   # mozilla/libdmg-hfsplus HEAD, 2026-12-16
SRC=${DMG_SRC:-/root/build/libdmg-hfsplus}
PREFIX=${HFS_PREFIX:-/root/opt/libdmg-hfsplus}

[ "$(id -u)" = 0 ] || { echo "run as root (wsl -u root)" >&2; exit 1; }
export DEBIAN_FRONTEND=noninteractive
apt-get install -y -q hfsprogs cmake zlib1g-dev libbz2-dev liblzma-dev

if [ ! -d "$SRC/.git" ]; then
	git clone -q https://github.com/mozilla/libdmg-hfsplus "$SRC"
fi
git -C "$SRC" checkout -q "$DMG_COMMIT"
test "$(git -C "$SRC" rev-parse HEAD)" = "$DMG_COMMIT" || { echo "unexpected commit" >&2; exit 1; }
# Volumes over 4 GB (M12 U2): the tool multiplied block numbers in 32 bits. And the volume mapped into memory, because
# with a seek and a read for every step in the catalog a root with 170000 files takes half an hour.
for n in 64bit-offsets mapped-volume; do
	P=$(cd "$(dirname "$0")" && pwd)/patches/libdmg-hfsplus-$n.patch
	patch -d "$SRC" -p1 -s -R --dry-run -f <"$P" >/dev/null 2>&1 || patch -d "$SRC" -p1 -s <"$P"
done

cmake -S "$SRC" -B "$SRC/build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$SRC/build" -j"$(nproc)" --target hfsplus
install -D -m 755 "$SRC/build/hfs/hfsplus" "$PREFIX/bin/hfsplus"

command -v mkfs.hfsplus
"$PREFIX/bin/hfsplus" 2>&1 | head -3 || true
