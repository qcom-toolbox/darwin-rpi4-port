#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M4: fetch the pinned Blueberry Pie OS kernel source and build kernel.development.bcm2711.
#
#   wsl -d Ubuntu-26.04 -u root -- bash build/xnu-bcm2711.sh
#
# Source: https://github.com/blueberrypieos/xnu, tag 12377.121.6+pie17 = Apple
# xnu-12377.121.6 (submodule) + 31 Blueberry Pie patches + xnu-overlay drivers.
# Needs build/darwin-toolchain.sh first. Output is copied to out/xnu/ in this repo.
set -euo pipefail

TAG=12377.121.6+pie17
COMMIT=7adef19d90cf0195643a3c3cd1f472140484eaac
REPO=$(cd "$(dirname "$0")/.." && pwd)
SRC=${XNU_SRC:-/root/build/bbp-xnu}
JOBS=${JOBS:-$(nproc)}

[ "$(id -u)" = 0 ] || { echo "run as root (wsl -u root)" >&2; exit 1; }
command -v /usr/lib/pietoolchain/toolchain/xnu-make >/dev/null || { echo "run build/darwin-toolchain.sh first" >&2; exit 1; }

if [ ! -d "$SRC/.git" ]; then
	git clone -q --branch "$TAG" https://github.com/blueberrypieos/xnu "$SRC"
fi
git -C "$SRC" checkout -q "$COMMIT"
test "$(git -C "$SRC" rev-parse HEAD)" = "$COMMIT" || { echo "unexpected commit" >&2; exit 1; }
git -C "$SRC" submodule update -q --init --depth 1 --jobs 8
git -C "$SRC" submodule status

make -f "$REPO/build/xnu-bcm2711.mk" -C "$SRC" kernel JOBS="$JOBS" OURS="$REPO"
if [ "${KEXTS:-0}" = 1 ]; then
	make -f "$REPO/build/xnu-bcm2711.mk" -C "$SRC" kexts JOBS="$JOBS" OURS="$REPO"
	KX=$SRC/debian/build/kexts
	rm -rf "$REPO/out/kexts" && mkdir -p "$REPO/out/kexts"
	cp -R "$KX/system/bcm2711/System.kext" "$KX/IONetworkingFamily/IONetworkingFamily.kext" \
		"$KX/Ethernet/PIEEthernet.kext" "$REPO/out/kexts/"
	find "$REPO/out/kexts" -maxdepth 3 -name Info.plist | sort
fi

K=$SRC/debian/build/kernels/bcm2711/obj/DEVELOPMENT_ARM64_BCM2711/kernel.development.bcm2711
mkdir -p "$REPO/out/xnu"
cp "$K" "$REPO/out/xnu/"
P=/usr/lib/pietoolchain/toolchain/prefix/bin
"$P/aarch64-apple-darwin-otool" -hv "$K"
"$P/aarch64-apple-darwin-otool" -l "$K" | grep -E 'segname|vmaddr|LC_UNIXTHREAD' | head -24
sha256sum "$REPO/out/xnu/kernel.development.bcm2711"
