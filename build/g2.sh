#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M11 G2: build Blueberry Pie's IOSurface.kext (pieosurface, tag blueberry-pie-os/2) and
# PIEGfx.kext + piegfxctl (piegfx, tag blueberry-pie-os/3) from source, for the BCM2711 only,
# against OUR kernel (out/kernel-dev, from build/kernel-dev.sh). Each kext's build runs
# pietoolchain's kextcheck.py against our System.kext: every kernel symbol it uses must be
# exported by our kernel.
#   wsl -d Ubuntu-26.04 -u root -- bash build/g2.sh
# Builds in /root/build/g2 (the SDK copy needs a Linux file system: its read-only headers
# cannot be overwritten on /mnt/c). Output: out/g2/{IOSurface.kext,PIEGfx.kext,piegfxctl}
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
G=${G2_WORK:-/root/build/g2}
KDEV=$REPO/out/kernel-dev
DEV=$G/devroot
[ -d "$KDEV/usr/lib/blueberry-pie-os/kernel/bcm2711/System.kext" ] || { echo "no $KDEV (run build/kernel-dev.sh)" >&2; exit 1; }
mkdir -p "$G" "$REPO/out/g2"

fetch() { # repo tag
	[ -d "$G/$1/.git" ] || git clone -q "https://github.com/blueberrypieos/$1" "$G/$1"
	git -C "$G/$1" checkout -q "$2"
}

fetch pieosurface blueberry-pie-os/2
make -C "$G/pieosurface" KERNEL_DEV="$KDEV" KEXT_SOCS=bcm2711 O="$G/out/IOSurface" >"$G/IOSurface.log" 2>&1 \
	|| { tail -30 "$G/IOSurface.log"; exit 1; }
grep "kernel symbols" "$G/IOSurface.log" || echo "IOSurface: up to date (kextcheck passed when it was built)"

# PIEGfx builds against the kernel-dev root plus pieosurface-dev (headers; IOSurface.kext as its library).
rm -rf "$DEV" && mkdir -p "$DEV" && cp -a "$KDEV/." "$DEV/"
make -C "$G/pieosurface" KERNEL_DEV="$KDEV" KEXT_SOCS=bcm2711 O="$G/out/IOSurface" install DESTDIR="$DEV" >>"$G/IOSurface.log" 2>&1
fetch piegfx blueberry-pie-os/3
make -C "$G/piegfx" KERNEL_DEV="$DEV" KEXT_SOCS=bcm2711 O="$G/out/PIEGfx" >"$G/PIEGfx.log" 2>&1 \
	|| { grep -E "error|Error" "$G/PIEGfx.log" | head -30; tail -8 "$G/PIEGfx.log"; exit 1; }
grep "kernel symbols" "$G/PIEGfx.log" || echo "PIEGfx: up to date (kextcheck passed when it was built)"

# piegfx-dev into the dev root too (headers; G3's builds use it through build/cross-root.sh).
make -C "$G/piegfx" KERNEL_DEV="$DEV" KEXT_SOCS=bcm2711 O="$G/out/PIEGfx" install DESTDIR="$DEV" >>"$G/PIEGfx.log" 2>&1

rm -rf "$REPO/out/g2/IOSurface.kext" "$REPO/out/g2/PIEGfx.kext"
cp -R "$G/out/IOSurface/IOSurface.kext" "$G/out/PIEGfx/kext/PIEGfx.kext" "$REPO/out/g2/"
cp "$G/out/PIEGfx/tools/piegfxctl" "$REPO/out/g2/"
(cd "$REPO/out/g2" && find IOSurface.kext PIEGfx.kext piegfxctl -type f -exec sha256sum {} +)
