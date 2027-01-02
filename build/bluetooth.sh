#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M17: Bluetooth. Apple's open IOSerialFamily, the driver for the serial port of the Pi 4's Bluetooth chip and the tool that
# prepares the chip. Output: out/bluetooth.
#   wsl -d Ubuntu-26.04 -u root -- bash build/bluetooth.sh        (after build/audio.sh, whose SDK it uses)
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd); O=${BT_OBJ:-/root/build/bluetooth}; X=$REPO/out/bluetooth
SDK=${AUDIO_OBJ:-/root/build/audio}/sdk; TC=/usr/lib/pietoolchain/toolchain; T=${XNU_SRC:-/root/build/bbp-xnu}/debian/build/tree/src
SYS=$REPO/out/kernel-dev/usr/lib/blueberry-pie-os/kernel
[ -f "$SDK/.ready" ] || { echo "run build/audio.sh first" >&2; exit 1; }
mkdir -p "$O" "$X"
env PIE_SDKROOT="$SDK" PIE_KERNEL_SOURCES="$T" KEXT_OBJ="$O/IOSerialFamily" KERNEL_BUILD="$O" KEXT_SYSTEM_DIR="$SYS" KEXT_SOCS=bcm2711 \
	bash "$TC/kernel/build-ioserial-kext.sh"
make -s -C "$REPO/kexts/PIEBluetooth" O="$O" KEXT_SDK="$SDK" KEXT_SYSTEM_DIR="$SYS" KEXT_LIBDIRS="$O/IOSerialFamily"
for k in IOSerialFamily PIEBluetooth; do mkdir -p "$X/$k.kext"; cp -r "$O/$k/$k.kext/." "$X/$k.kext/"; done
export PIE_SDKROOT=$TC/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
for t in userland/bluetooth/pie-bluetooth:pie-bluetooth tests/bluetooth/keyboard:test-keyboard; do        # the second is for tests only
	"$TC/bin/cc" -target arm64-apple-macosx12.0 -mcpu=cortex-a72+nocrypto -fno-stack-protector -O2 -Wall -Wextra -Wno-deprecated-declarations \
		-c "$REPO/${t%:*}.c" -o "$O/tool.o"
	ld64.lld-21 -arch arm64 -platform_version macos 12.0 12.0 -fixup_chains -adhoc_codesign -S -w -syslibroot "$PIE_SDKROOT" \
		-o "$X/${t#*:}" "$O/tool.o" -framework IOKit -framework CoreFoundation -lSystem
	chmod 755 "$X/${t#*:}"
done
find "$X" -type f | sort | xargs -d '\n' ls -la | awk '{print $5, $NF}'
