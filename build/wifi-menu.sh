#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# The Wi-Fi menu for the menu bar and its helper. Output: out/wifi-menu.
#   wsl -d Ubuntu-26.04 -u root -- bash build/wifi-menu.sh
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd); O=${WIFI_MENU_OBJ:-/root/build/wifi-menu}; X=$REPO/out/wifi-menu; U=$REPO/userland/wifi
TC=/usr/lib/pietoolchain/toolchain; A="$X/Pi Wi-Fi.app/Contents"; mkdir -p "$O" "$A/MacOS"
export PIE_SDKROOT=$TC/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
cc=("$TC/bin/cc" -target arm64-apple-macosx12.0 -mcpu=cortex-a72+nocrypto -fno-stack-protector -O2 -Wall -Wextra -Wno-deprecated-declarations -Wno-unused-result)
ld=(ld64.lld-21 -arch arm64 -platform_version macos 12.0 12.0 -fixup_chains -adhoc_codesign -S -w -syslibroot "$PIE_SDKROOT")
"${cc[@]}" -c "$U/pie-wifi-helper.c" -o "$O/helper.o"; "${ld[@]}" -o "$X/pie-wifi-helper" "$O/helper.o" -lSystem
"${cc[@]}" -x c -c "$U/menu/PIEWiFiMenu.m" -o "$O/menu.o"; "${ld[@]}" -o "$A/MacOS/PIEWiFiMenu" "$O/menu.o" -lSystem
cp "$U/menu/Info.plist" "$A/"; chmod 755 "$X/pie-wifi-helper" "$A/MacOS/PIEWiFiMenu"
find "$X" -type f | sort | xargs -d '\n' ls -la | awk '{print $5, $NF}'
