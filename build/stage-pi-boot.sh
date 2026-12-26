#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Assemble the files of a Raspberry Pi 4 boot partition (FAT32, first partition of an SD
# card or USB drive) into out/pi-boot/, ready to copy. Writes nothing to any disk.
#
#   wsl -d Ubuntu -- bash build/stage-pi-boot.sh [bundle]      (default bundle: out/m8.bundle)
#   EXTRA_CONFIG='total_mem=1024' ...                          (extra config.txt lines)
#   FALLBACK_BUNDLE=out/m8.bundle ... out/m9-hw.bundle         (M9: disk root + RAM-disk fallback)
#
# Firmware files come from raspberrypi/firmware at the commit tests/qemu/fetch-dtb.sh pins,
# each checked against a SHA-256 recorded on first fetch in build/pi-firmware.sha256.
# Layout and settings: docs/hw/usb-boot.md, docs/hw/serial-console.md.
set -euo pipefail

REPO=$(cd "$(dirname "$0")/.." && pwd)
FW_COMMIT=65b6a5a78b5b8e9e9f1832ade0bb8749bca72c98   # same as tests/qemu/fetch-dtb.sh
BASE=https://raw.githubusercontent.com/raspberrypi/firmware/$FW_COMMIT/boot
BUNDLE=${1:-$REPO/out/m8.bundle}
OUT=$REPO/out/pi-boot
SUMS=$REPO/build/pi-firmware.sha256
CACHE=$REPO/out/pi-firmware-cache

[ -f "$BUNDLE" ] || { echo "no bundle $BUNDLE" >&2; exit 1; }
make -s -C "$REPO/bootloader/american-pie"

mkdir -p "$CACHE/overlays"
touch "$SUMS"
for f in start4.elf fixup4.dat bcm2711-rpi-4-b.dtb overlays/disable-bt.dtbo overlays/vc4-kms-v3d-pi4.dtbo overlays/overlay_map.dtb; do
	[ -f "$CACHE/$f" ] || curl -fsSL -o "$CACHE/$f" "$BASE/$f"
	sum=$(sha256sum "$CACHE/$f" | cut -d' ' -f1)
	want=$(awk -v f="$f" '$2 == f { print $1 }' "$SUMS")
	if [ -z "$want" ]; then
		echo "$sum $f" >>"$SUMS"; echo "recorded $f $sum"
	elif [ "$want" != "$sum" ]; then
		echo "checksum mismatch for $f" >&2; exit 1
	fi
done

rm -rf "$OUT"
mkdir -p "$OUT/overlays"
cp "$CACHE/start4.elf" "$CACHE/fixup4.dat" "$CACHE/bcm2711-rpi-4-b.dtb" "$OUT/"
cp "$CACHE/overlays/disable-bt.dtbo" "$OUT/overlays/"
# M11 G2: vc4-kms-v3d-pi4 enables the gpu (brcm,bcm2711-vc5), hvs and v3d nodes that PIEGfx
# matches, as Blueberry Pie's Pi 4 config.txt does (`dtoverlay=vc4-kms-v3d` below).
cp "$CACHE/overlays/vc4-kms-v3d-pi4.dtbo" "$OUT/overlays/"
# overlay_map.dtb: the firmware's table that turns `dtoverlay=vc4-kms-v3d` into the Pi 4 file
# vc4-kms-v3d-pi4.dtbo. Without it the firmware looks for overlays/vc4-kms-v3d.dtbo, does not
# find it and carries on without the overlay (its UART log, DEVLOG 2026-12-18 G2).
cp "$CACHE/overlays/overlay_map.dtb" "$OUT/overlays/"
# Our own overlays (bootloader/overlays/*.dts), compiled here; enabled only through EXTRA_CONFIG.
command -v dtc >/dev/null || sudo apt-get install -y -q device-tree-compiler >/dev/null
for s in "$REPO"/bootloader/overlays/*.dts; do
	dtc -q -@ -I dts -O dtb -o "$OUT/overlays/$(basename "${s%.dts}").dtbo" "$s"
done
cp "$REPO/bootloader/american-pie/american-pie.bin" "$OUT/"
cp "$BUNDLE" "$OUT/xnu.bundle"
# FALLBACK_BUNDLE: a second bundle kept beside it as xnu-fallback.bundle; to boot it, change
# config.txt's initramfs line to "initramfs xnu-fallback.bundle followkernel".
if [ -n "${FALLBACK_BUNDLE:-}" ]; then
	cp "$FALLBACK_BUNDLE" "$OUT/xnu-fallback.bundle"
fi
cat >"$OUT/config.txt" <<'EOF'
# darwin-rpi4-port: American Pi(e) boots xnu (docs/hw/usb-boot.md)
arm_64bit=1
kernel=american-pie.bin
initramfs xnu.bundle followkernel
# Serial console on header pins 8/10 at 115200 8N1 (docs/hw/serial-console.md)
enable_uart=1
dtoverlay=disable-bt
# Full processor speed, 1500 MHz. Otherwise the firmware leaves it at 600 until a system asks for more, which our
# kernel does not do (measured: 597 MHz, DEVLOG 2026-12-25). The firmware still slows down when it gets too hot.
force_turbo=1
# HDMI0 (next to USB-C): drive it even if the monitor is not detected at power-on, as HDMI
# (not DVI), at CEA 1080p60, no overscan border. Without these the owner's monitor never
# showed a picture, and the firmware often reported no display at all (DEVLOG 2026-12-18).
hdmi_force_hotplug=1
hdmi_drive=2
hdmi_group=1
hdmi_mode=16
disable_overscan=1
# M11 G2: the KMS overlay enables the display (HVS, HDMI) and V3D GPU nodes for PIEGfx; the
# firmware maps the name to vc4-kms-v3d-pi4.dtbo through overlays/overlay_map.dtb. The boot
# text stays visible on HDMI with it (owner, 2026-12-18).
dtoverlay=vc4-kms-v3d
EOF
# EXTRA_CONFIG: more config.txt lines for one hardware experiment (recorded in the file).
if [ -n "${EXTRA_CONFIG:-}" ]; then
	printf '# Experiment (EXTRA_CONFIG):\n%s\n' "$EXTRA_CONFIG" >>"$OUT/config.txt"
fi
printf -- '-v\n' >"$OUT/cmdline.txt"

# U2_BUNDLE (M12): one more bundle, xnu-u2.bundle, and config.txt boots it. To go back to xnu.bundle,
# change config.txt's initramfs line.
if [ -n "${U2_BUNDLE:-}" ]; then
	cp "$U2_BUNDLE" "$OUT/xnu-u2.bundle"
	sed -i 's/^initramfs xnu.bundle followkernel$/# normal boot: initramfs xnu.bundle followkernel\ninitramfs xnu-u2.bundle followkernel/' "$OUT/config.txt"
	grep -q '^initramfs xnu-u2.bundle followkernel$' "$OUT/config.txt" || { echo "config.txt: no initramfs line" >&2; exit 1; }
fi

# U3_BUNDLE (M12): the same with xnu-u3.bundle, which then is the one config.txt boots.
if [ -n "${U3_BUNDLE:-}" ]; then
	cp "$U3_BUNDLE" "$OUT/xnu-u3.bundle"
	sed -i -E 's/^initramfs (xnu(-u2)?\.bundle) followkernel$/# other boot: initramfs \1 followkernel\ninitramfs xnu-u3.bundle followkernel/' "$OUT/config.txt"
	[ "$(grep -c '^initramfs xnu-u3.bundle followkernel$' "$OUT/config.txt")" = 1 ] || { echo "config.txt: no initramfs line" >&2; exit 1; }
fi

# U3S_BUNDLE (M12): one more bundle that config.txt only names, xnu-u3s.bundle (single-user mode, for repairs).
if [ -n "${U3S_BUNDLE:-}" ]; then
	cp "$U3S_BUNDLE" "$OUT/xnu-u3s.bundle"
	sed -i 's/^initramfs xnu-u3.bundle followkernel$/# single-user mode: initramfs xnu-u3s.bundle followkernel\n&/' "$OUT/config.txt"
fi

# OLD_U3_BUNDLE: the bundle that is known to work, kept beside a new xnu-u3.bundle as xnu-u3-old.bundle.
if [ -n "${OLD_U3_BUNDLE:-}" ]; then
	cp "$OLD_U3_BUNDLE" "$OUT/xnu-u3-old.bundle"
	sed -i 's/^initramfs xnu-u3.bundle followkernel$/# earlier system: initramfs xnu-u3-old.bundle followkernel\n&/' "$OUT/config.txt"
	grep -q '^# earlier system: ' "$OUT/config.txt" || { echo "config.txt: no initramfs line" >&2; exit 1; }
fi

# OLD_LOADER: an earlier american-pie.bin that is known to work, kept beside the new one as american-pie-old.bin.
if [ -n "${OLD_LOADER:-}" ]; then
	cp "$OLD_LOADER" "$OUT/american-pie-old.bin"
	sed -i 's/^kernel=american-pie.bin$/# earlier bootloader: kernel=american-pie-old.bin\n&/' "$OUT/config.txt"
	grep -q '^# earlier bootloader: ' "$OUT/config.txt" || { echo "config.txt: no kernel line" >&2; exit 1; }
fi

(cd "$OUT" && find . -type f | sort | xargs sha256sum) >"$REPO/out/pi-boot.manifest"
du -sh "$OUT"
cat "$REPO/out/pi-boot.manifest"
