#!/usr/bin/env bash
# Fetch the Raspberry Pi 4 Model B device tree from the official firmware repository,
# pinned to one commit, into tests/qemu/dtb/ (git-ignored). The same file the real
# Pi 4 firmware loads from the boot partition.
set -euo pipefail

FW_COMMIT=65b6a5a78b5b8e9e9f1832ade0bb8749bca72c98   # raspberrypi/firmware master, 2026-12-14 ("kernel: Bump to 6.18.68")
DIR=$(cd "$(dirname "$0")" && pwd)/dtb
mkdir -p "$DIR"

curl -fsSL -o "$DIR/bcm2711-rpi-4-b.dtb" \
    "https://raw.githubusercontent.com/raspberrypi/firmware/$FW_COMMIT/boot/bcm2711-rpi-4-b.dtb"

if [ -f "$DIR/bcm2711-rpi-4-b.dtb.sha256" ]; then
	(cd "$DIR" && sha256sum -c bcm2711-rpi-4-b.dtb.sha256)
else
	(cd "$DIR" && sha256sum bcm2711-rpi-4-b.dtb | tee bcm2711-rpi-4-b.dtb.sha256)
fi
