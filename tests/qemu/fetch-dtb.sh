#!/usr/bin/env bash
# Fetch the Raspberry Pi 4 Model B device tree, and the disable-bt overlay that real
# hardware needs for the serial console (docs/hw/serial-console.md), from the official
# firmware repository, pinned to one commit, into tests/qemu/dtb/ (git-ignored). Then
# make bcm2711-rpi-4-b-disable-bt.dtb: the tree with the overlay applied by fdtoverlay,
# as the firmware applies `dtoverlay=disable-bt` on the Pi.
set -euo pipefail

FW_COMMIT=65b6a5a78b5b8e9e9f1832ade0bb8749bca72c98   # raspberrypi/firmware master, 2026-12-14 ("kernel: Bump to 6.18.68")
BASE=https://raw.githubusercontent.com/raspberrypi/firmware/$FW_COMMIT/boot
DIR=$(cd "$(dirname "$0")" && pwd)/dtb
mkdir -p "$DIR"

fetch() { # remote path, local name
	curl -fsSL -o "$DIR/$2" "$BASE/$1"
	if [ -f "$DIR/$2.sha256" ]; then
		(cd "$DIR" && sha256sum -c "$2.sha256")
	else
		(cd "$DIR" && sha256sum "$2" | tee "$2.sha256")
	fi
}
fetch bcm2711-rpi-4-b.dtb bcm2711-rpi-4-b.dtb
fetch overlays/disable-bt.dtbo disable-bt.dtbo
fetch overlays/vc4-kms-v3d-pi4.dtbo vc4-kms-v3d-pi4.dtbo

command -v fdtoverlay >/dev/null || sudo -n apt-get install -y -q device-tree-compiler >/dev/null
fdtoverlay -i "$DIR/bcm2711-rpi-4-b.dtb" -o "$DIR/bcm2711-rpi-4-b-disable-bt.dtb" "$DIR/disable-bt.dtbo"
echo "made $DIR/bcm2711-rpi-4-b-disable-bt.dtb"
# M11 G2: plus vc4-kms-v3d-pi4 (the gpu, hvs and v3d nodes enabled), as `dtoverlay=vc4-kms-v3d`.
fdtoverlay -i "$DIR/bcm2711-rpi-4-b-disable-bt.dtb" -o "$DIR/bcm2711-rpi-4-b-kms.dtb" "$DIR/vc4-kms-v3d-pi4.dtbo"
echo "made $DIR/bcm2711-rpi-4-b-kms.dtb"
