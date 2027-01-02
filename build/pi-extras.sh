#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Packs sound (build/audio.sh), Bluetooth (build/bluetooth.sh) and the Wi-Fi menu (build/wifi-menu.sh) for a Pi that runs:
# out/pi-extras/{files.tar,install.sh}. Copy both to the Pi; install.sh explains itself.
#   wsl -d Ubuntu-26.04 -u root -- bash build/pi-extras.sh
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd); O=${EXTRAS_OBJ:-/root/build/extras}; X=$REPO/out/pi-extras; R=$O/root
K=usr/local/lib/kexts; mkdir -p "$O" "$X"; find "$O" -mindepth 1 -delete
mkdir -p "$R/$K" "$R/usr/local/sbin" "$R/usr/local/libexec" "$R/Library/Audio/Plug-Ins/HAL" "$R/Library/LaunchDaemons" "$R/Library/LaunchAgents" "$R/Applications"
cp -r "$REPO/out/audio/PIEAudio.kext" "$REPO/out/bluetooth/IOSerialFamily.kext" "$REPO/out/bluetooth/PIEBluetooth.kext" "$R/$K/"
cp -r "$REPO/out/audio/PIEAudio.driver" "$R/Library/Audio/Plug-Ins/HAL/"
cp "$REPO/out/audio/pie-beep" "$REPO/out/bluetooth/pie-bluetooth" "$R/usr/local/sbin/"
cp "$REPO/out/wifi-menu/pie-wifi-helper" "$R/usr/local/libexec/"; cp -r "$REPO/out/wifi-menu/Pi Wi-Fi.app" "$R/Applications/"
tr -d '\r' <"$REPO/userland/audio/pie-drivers-start" >"$R/usr/local/libexec/pie-drivers-start"
tr -d '\r' <"$REPO/userland/audio/darwin-rpi4.drivers.plist" >"$R/Library/LaunchDaemons/darwin-rpi4.drivers.plist"
tr -d '\r' <"$REPO/userland/wifi/darwin-rpi4.wifi.helper.plist" >"$R/Library/LaunchDaemons/darwin-rpi4.wifi.helper.plist"
tr -d '\r' <"$REPO/userland/wifi/menu/darwin-rpi4.wifi.menu.plist" >"$R/Library/LaunchAgents/darwin-rpi4.wifi.menu.plist"
find "$R" -type d -exec chmod 755 {} +; find "$R" -type f -exec chmod 644 {} +
chmod 755 "$R"/usr/local/*bin/* "$R"/usr/local/libexec/* "$R"/$K/*/Contents/MacOS/* "$R"/Library/Audio/Plug-Ins/HAL/*/Contents/MacOS/* "$R/Applications/Pi Wi-Fi.app/Contents/MacOS/"*
(cd "$R"; find $K Library/Audio/Plug-Ins/HAL usr/local/sbin usr/local/libexec Library/LaunchDaemons Library/LaunchAgents Applications -mindepth 1 -maxdepth 1 | sort) >"$O/THINGS"
(cd "$O"; find root -type f -print0 | sort -z | xargs -0 sha256sum >SUMS)
tar -C "$O" --owner=0 --group=0 --numeric-owner --format=ustar -cf "$X/files.tar" THINGS SUMS root
tr -d '\r' <"$REPO/userland/install-sound-bluetooth-wifi.sh" >"$X/install.sh"; sh -n "$X/install.sh"; sh -n "$R/usr/local/libexec/pie-drivers-start"
tr -d "\r" <"$REPO/userland/try-sound-bluetooth.sh" >"$X/try.sh"; sh -n "$X/try.sh"
cat "$O/THINGS"; ls -la "$X" | awk '{ print $5, $NF }'; sha256sum "$X/files.tar" | cut -c1-16
