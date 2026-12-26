#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M12 U3: the first normal boot of u3-full.img, in QEMU and written into a copy of it. XNU services build
# databases at their first start; lsd (LaunchServices) registers every app and plug-in and checks their
# signatures, more than half an hour of a whole core on the Pi. Done once here, the Pi finds them ready.
#   wsl -d Ubuntu-26.04 -u root -- bash tests/qemu/mk-u3-firstboot.sh prepare     (copy: u3-first.img)
#   wsl -d Ubuntu-26.04 -u root -- bash tests/qemu/u2-share.sh 3600 &
#   wsl -d Ubuntu -- bash tests/qemu/mk-u3-firstboot.sh boot
#   wsl -d Ubuntu-26.04 -u root -- bash tests/qemu/mk-u3-firstboot.sh finish      (check; becomes u3-full.img)
# The -fast QEMU is good enough here: it only produces data. Test the result with -pi4.
set -euo pipefail
cd "$(dirname "$0")/../.."
OUT=${OUT:-/root/build/u2} MB=${MB:-12000}
case "${1:-}" in
prepare)
	cp --sparse=always "$OUT/u3-full.img" "$OUT/u3-first.img"; chmod a+rw "$OUT/u3-first.img" ;;
boot)
	QEMU=${QEMU:-$HOME/opt/qemu-v11.1.4/bin/qemu-system-aarch64-fast} SD=u3-first.img SNAPSHOT=off \
		EXPECT=tests/qemu/U3-firstboot-expected.txt EXTRA=panic_on_crash_disabled=1 INPUT=tests/qemu/U3-firstboot-input.txt \
		QEMU_ARGS=-no-reboot INPUT_WAIT='root# ' INPUT_GAP=3000 bash tests/qemu/run-u2.sh "${SECONDS_MAX:-3000}" ;;
finish)
	L=$(losetup --show -f -o 1048576 --sizelimit $((MB * 1048576)) "$OUT/u3-first.img"); trap 'losetup -d "$L"' EXIT
	fsck.hfsplus -fp "$L" >"$OUT/u3-first-fsck.log" 2>&1 || true          # replays the journal
	fsck.hfsplus -fn "$L" >>"$OUT/u3-first-fsck.log" 2>&1 || true
	cat "$OUT/u3-first-fsck.log"
	sed -n '/-fn/,$p;/Checking volume/,$p' "$OUT/u3-first-fsck.log" | grep -q 'appears to be OK\|Volume header needs minor repair' || { echo "the image is not clean" >&2; exit 1; }
	losetup -d "$L"; trap - EXIT
	sync "$OUT/u3-first.img"; mv -f "$OUT/u3-first.img" "$OUT/u3-full.img"; ls -las "$OUT/u3-full.img" ;;
*)	sed -n '3,13p' "$0"; exit 2 ;;
esac
