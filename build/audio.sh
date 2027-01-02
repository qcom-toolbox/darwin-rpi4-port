#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M17: sound. The kernel driver for the Pi 4's headphone jack (kexts/PIEAudio). Output: out/audio.
#   wsl -d Ubuntu-26.04 -u root -- bash build/audio.sh        (after build/xnu-bcm2711.sh KEXTS=1 and build/kernel-dev.sh)
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd); O=${AUDIO_OBJ:-/root/build/audio}; X=$REPO/out/audio
TC=/usr/lib/pietoolchain/toolchain; F=$REPO/out/kernel-dev
[ -d "$F/usr/lib/blueberry-pie-os/kernel/bcm2711/System.kext" ] || { echo "run build/kernel-dev.sh first" >&2; exit 1; }
mkdir -p "$O" "$X"
# pietoolchain's SDK with our kernel's headers on top.
if [ ! -f "$O/sdk/.ready" ] || [ "$F" -nt "$O/sdk/.ready" ]; then
	mkdir -p "$O/sdk"; cp -a "$TC/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk/." "$O/sdk/"
	for d in System usr/include usr/lib; do [ ! -d "$F/$d" ] || cp -a "$F/$d/." "$O/sdk/$d/"; done
	touch "$O/sdk/.ready"
fi
make -s -C "$REPO/kexts/PIEAudio" O="$O" KEXT_SDK="$O/sdk" KEXT_SYSTEM_DIR="$F/usr/lib/blueberry-pie-os/kernel"
mkdir -p "$X/PIEAudio.kext"; cp -r "$O/PIEAudio/PIEAudio.kext/." "$X/PIEAudio.kext/"
# The plug-in of the system's sound server and the test program.
export PIE_SDKROOT=$TC/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk; U=$REPO/userland/audio; B=$X/PIEAudio.driver/Contents
cc=("$TC/bin/cc" -target arm64-apple-macosx12.0 -mcpu=cortex-a72+nocrypto -fno-stack-protector -O2 -fassociative-math -fno-signed-zeros -fno-trapping-math -Wall -Wno-multichar -fvisibility=hidden)
ld=(ld64.lld-21 -arch arm64 -platform_version macos 12.0 12.0 -fixup_chains -adhoc_codesign -S -w -syslibroot "$PIE_SDKROOT")
"${cc[@]}" -c "$U/PIEAudioHAL.c" -o "$O/hal.o"; "${cc[@]}" -c "$U/pie-beep.c" -o "$O/beep.o"; "${cc[@]}" -c "$REPO/tests/audio/device.c" -o "$O/device.o"
"${ld[@]}" -bundle -exported_symbol _PIEAudioCreate -o "$O/hal" "$O/hal.o" -framework IOKit -framework CoreFoundation -lSystem
mkdir -p "$B/MacOS"; python3 "$REPO/graphics/metal/universal.py" "$O/hal" "$B/MacOS/PIEAudio"; cp "$U/Info.plist" "$B/"; chmod 755 "$B/MacOS/PIEAudio"
"${ld[@]}" -o "$X/pie-beep" "$O/beep.o" -framework IOKit -framework CoreFoundation -lSystem; chmod 755 "$X/pie-beep"
"${ld[@]}" -o "$X/test-device" "$O/device.o" -framework CoreFoundation -lSystem; chmod 755 "$X/test-device"      # only for trying, not installed
find "$X" -type f | sort | xargs -d '\n' ls -la | awk '{print $5, $NF}'
