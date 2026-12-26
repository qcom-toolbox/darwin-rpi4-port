#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M15: collect what is new for the Pi's XNU partition into one folder: install.sh and the files it puts in place
# (userland/update). It then goes onto a copy of the partition (tests/qemu/pi-root-update.sh prepare) or over ssh.
#   wsl -d Ubuntu-26.04 -u root -- bash build/pi-update-tree.sh OUT [LOGIN_FILE] [AUTHORIZED_KEYS]
# LOGIN_FILE ("name:password"): with it the user is logged in at boot without asking. OUT then has the password in a
# form anybody can read (tools/mac_autologin.py): keep it out of the repository.
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:?folder} LOGIN=${2:-} KEYS=${3:-}
[ ! -e "$OUT" ] || { echo "$OUT is there already" >&2; exit 1; }
make -s -C "$REPO/userland/kextload"
R=$OUT/root; mkdir -p "$R"/usr/local/{lib/kexts,sbin,libexec} "$R/System/Library/LaunchDaemons"
for k in System IONetworkingFamily PIEEthernet; do cp -r "$REPO/out/kexts/$k.kext" "$R/usr/local/lib/kexts/"; done
cp "$REPO/userland/kextload/kextload" "$R/usr/local/sbin/pie-kextload"
for f in pie-ethernet pie-netservice; do tr -d "\r" <"$REPO/userland/ethernet/$f" >"$R/usr/local/libexec/$f"; done
tr -d '\r' <"$REPO/userland/ethernet/darwin-rpi4.ethernet.plist" >"$R/System/Library/LaunchDaemons/darwin-rpi4.ethernet.plist"
tr -d '\r' <"$REPO/userland/update/install.sh" >"$OUT/install.sh"
if [ -d "$REPO/out/wifi" ]; then # build/wifi.sh
	for k in PIE80211Family PIEbwfm; do cp -r "$REPO/out/wifi/$k.kext" "$R/usr/local/lib/kexts/"; done
	cp "$REPO/out/wifi/pie-wifi" "$R/usr/local/sbin/"
	mkdir -p "$R/usr/share/firmware/brcm"; cp "$REPO"/out/wifi/firmware/* "$R/usr/share/firmware/brcm/"
	tr -d '\r' <"$REPO/userland/wifi/pie-wifi-start" >"$R/usr/local/libexec/pie-wifi-start"
	tr -d '\r' <"$REPO/userland/wifi/darwin-rpi4.wifi.plist" >"$R/System/Library/LaunchDaemons/darwin-rpi4.wifi.plist"
fi
if [ -n "$LOGIN" ]; then
	w=$(mktemp -d); python3 "$REPO/tools/mac_autologin.py" "$LOGIN" "$w"
	mkdir -p "$R/private/etc"; cp "$w/private/etc/kcpassword" "$R/private/etc/"; cut -d: -f1 "$LOGIN" | tr -d '\r\n' >"$OUT/login"
	rm "$w/private/etc/kcpassword" "$w/Library/Preferences/com.apple.loginwindow.plist"
fi
[ -z "$KEYS" ] || tr -d '\r' <"$KEYS" >"$OUT/authorized_keys"
find "$OUT" -type f | wc -l; du -sh "$OUT"
