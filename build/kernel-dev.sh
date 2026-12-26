#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# G2: a kernel development root (what Blueberry Pie's blueberry-pie-os-kernel-dev package holds)
# for OUR kernel build: kexts such as IOSurface and PIEGfx are compiled and checked against it.
# Same steps as the end of blueberrypieos/xnu debian/rules "install" (tag 12377.121.6+pie17,
# BSD-2-Clause, (c) 2026 The Blueberry Pie OS Authors), for the BCM2711 only:
#   - the PIE private headers (GPIO, DMA, regulator, thermal) into the kernel SDK;
#   - debian/sdk-delta.sh: every file of the kernel SDK that differs from pietoolchain's SDK;
#   - usr/lib/blueberry-pie-os/kernel/bcm2711/System.kext (this kernel's symbol sets).
#   wsl -d Ubuntu-26.04 -u root -- bash build/kernel-dev.sh      (after build/xnu-bcm2711.sh, KEXTS=1)
# Output: out/kernel-dev
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
X=${XNU_SRC:-/root/build/bbp-xnu}
W=$X/debian/build
SDK=/usr/lib/pietoolchain/toolchain/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
KSDK=$W/sdk/MacOSX.sdk
OUT=$REPO/out/kernel-dev
SYS=$W/kexts/system/bcm2711/System.kext
[ -d "$KSDK" ] || { echo "no $KSDK (run build/xnu-bcm2711.sh)" >&2; exit 1; }
[ -d "$SYS" ] || { echo "no $SYS (run KEXTS=1 build/xnu-bcm2711.sh)" >&2; exit 1; }

P=$KSDK/System/Library/Frameworks/Kernel.framework/Versions/A/PrivateHeaders/pie
mkdir -p "$P"
install -m 444 "$X"/kexts/GPIO/include/PieGPIO.h "$X"/kexts/GPIO/include/PieGPIOKernel.h \
	"$X"/kexts/DMA/include/PIEDMA.h "$X"/kexts/DMA/include/PIEDMAKernel.h \
	"$X"/xnu-overlay/iokit/Drivers/rockchip/PieRegulator.h "$X"/xnu-overlay/iokit/Drivers/rockchip/PieThermal.h "$P"/

rm -rf "$OUT" && mkdir -p "$OUT"
bash "$X/debian/sdk-delta.sh" "$SDK" "$KSDK" "$OUT"
mkdir -p "$OUT/usr/lib/blueberry-pie-os/kernel/bcm2711"
cp -R "$SYS" "$OUT/usr/lib/blueberry-pie-os/kernel/bcm2711/"
echo "kernel-dev: $(find "$OUT" -type f | wc -l) files"
ls "$OUT" "$OUT/usr/lib/blueberry-pie-os/kernel/bcm2711"
