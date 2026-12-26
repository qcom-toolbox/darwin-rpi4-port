#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M15: the Wi-Fi driver for the Pi 4's CYW43455 (Blueberry Pie's piewifi: OpenBSD's net80211 and bwfm as kexts, and the
# tool pie-wifi) and the chip's firmware, for our kernel. Output: out/wifi.
#   wsl -d Ubuntu-26.04 -u root -- bash build/wifi.sh        (after build/xnu-bcm2711.sh KEXTS=1 and build/kernel-dev.sh)
# Downloads about 3 MB from GitHub, everything pinned; from OpenBSD only the files the driver is built from.
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
D=${WIFI_SRC:-/root/build/wifi}
PIEWIFI=8c78e18fb094fb6f8a5af81d5c00ef283e513ece          # BSD-2-Clause
FIRMWARE=46a3b2dd57c30c3259074adfb7f353641d453af4         # the firmware itself: LICENCE.cypress
OPENBSD=58ef3138855e39db066749e3b8e95b21b7471144          # the commit piewifi's submodule names
SUMS=$REPO/build/wifi-openbsd.sha1                        # git's hashes of those files
mkdir -p "$D"
get() {
	[ -d "$D/$1/.git" ] || git clone -q --filter=blob:none --no-checkout "https://github.com/blueberrypieos/$1" "$D/$1"
	git -C "$D/$1" checkout -q "$2"; test "$(git -C "$D/$1" rev-parse HEAD)" = "$2"
}
get piewifi $PIEWIFI; get pie-firmware-brcm $FIRMWARE
S=$D/piewifi/src/openbsd-src
while read -r sum p; do
	[ -f "$S/$p" ] || { mkdir -p "$S/${p%/*}"; curl -sSf --retry 3 -o "$S/$p" "https://raw.githubusercontent.com/openbsd/src/$OPENBSD/$p"; }
	[ "$(git hash-object --no-filters "$S/$p")" = "$sum" ] || { echo "not the expected file: $p" >&2; exit 1; }
done < <(tr -d '\r' <"$SUMS")

O=$D/obj; F=$REPO/out/kernel-dev
[ -d "$F/usr/lib/blueberry-pie-os/kernel/bcm2711/System.kext" ] || { echo "run build/kernel-dev.sh first" >&2; exit 1; }
cd "$D/piewifi"
A=(KERNEL_DEV="$F" O="$O" KEXT_SOCS=bcm2711 IONETWORKING_KEXT_DIR="$REPO/out/kexts")
for m in PIE80211Family PIEbwfm; do make -s -j"${JOBS:-8}" -f $m/Makefile "${A[@]}"; done
# The tool, as its own Makefile builds it, but with XNU's PBKDF2 in place of OpenSSL's (userland/wifi/openssl/evp.h).
mkdir -p "$O/piewifi"
PIE_SDKROOT=$O/sdk /usr/lib/pietoolchain/toolchain/bin/cc -isysroot "$O/sdk" -Os -Wall -Werror -IPIE80211Family/include \
	-I"$REPO/userland/wifi" -o "$O/piewifi/pie-wifi" piewifi/pie-wifi.c piewifi/netfile.c piewifi/retry.c -Wl,-adhoc_codesign

X=$REPO/out/wifi; mkdir -p "$X/firmware"
for k in PIE80211Family PIEbwfm; do mkdir -p "$X/$k.kext"; cp -r "$O/$k/$k.kext/." "$X/$k.kext/"; done
cp "$O/piewifi/pie-wifi" "$X/"
cp "$D/pie-firmware-brcm/cypress/cyfmac43455-sdio.bin" "$X/firmware/brcmfmac43455-sdio.bin"
cp "$D/pie-firmware-brcm/cypress/cyfmac43455-sdio.clm_blob" "$X/firmware/brcmfmac43455-sdio.clm_blob"
cp "$D/pie-firmware-brcm/brcm/brcmfmac43455-sdio.raspberrypi,4-model-b.txt" "$X/firmware/"
cp "$D/pie-firmware-brcm/LICENSES/LICENCE.cypress" "$X/firmware/"
find "$X" -type f | sort | xargs -d '\n' ls -la | awk '{print $5, $NF}'
