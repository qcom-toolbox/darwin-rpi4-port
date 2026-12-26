#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M12 U2: boot the image of tests/qemu/mk-u2-sd.sh (Apple's dyld, cache and programs) on raspi4b.
#   wsl -d Ubuntu-26.04 -u root -- bash tests/qemu/u2-share.sh 120 &     (shares the image)
#   wsl -d Ubuntu -- bash tests/qemu/run-u2.sh [seconds]
# SD=pi-sd.img BUNDLE=u2-hw.bundle: the real drive's three-partition layout (mk-u2-sd.sh PI=1).
# snapshot=on: guest writes go to a temporary file, so the image stays as built. SNAPSHOT=off: into the image.
# FORMAT=qcow2: the image is an overlay (qemu-img create -b).
set -euo pipefail
cd "$(dirname "$0")/../.."
U=${U2_DIR:-/mnt/wsl/u2}
SD=${SD:-sd.img}
for _ in 1 2 3 4 5 6 7 8 9 10; do [ -r "$U/$SD" ] && break; sleep 1; done
[ -r "$U/$SD" ] || { echo "no $U/$SD (run tests/qemu/mk-u2-sd.sh in Ubuntu-26.04)" >&2; exit 2; }
# On a busy host a virtual CPU can stand still for longer than xnu waits for a spinlock (48 ms): a panic
# with the lock already free. For the -fast and -pi4f QEMUs (long GUI sessions), wait 20 times as long.
case "${QEMU:-}" in *-fast|*-pi4f) EXTRA="ml-timeout-global-scale=20 ${EXTRA:-}" ;; esac
# QEMU's raspi4b describes only the RAM below 1 GB in its device tree; tell the bootloader about the rest.
# PIE_RASPI4B_4GB=1 (our QEMU builds, build/qemu.sh): 4 GB, up to the peripherals at 0xfc000000. Otherwise 2 GB.
case "${EXTRA:-}" in *pieboot.addmem=*) ;; *)
	EXTRA="pieboot.addmem=0x40000000,$([ -n "${PIE_RASPI4B_4GB:-}" ] && echo 0xbc000000 || echo 0x40000000) ${EXTRA:-}" ;;
esac
exec bash tests/qemu/run-raspi4b.sh "${EXPECT:-tests/qemu/U2-expected.txt}" "${1:-90}" -- -initrd "$U/${BUNDLE:-u2.bundle}" \
	-drive if=sd,format=${FORMAT:-raw},snapshot=${SNAPSHOT:-on},file="$U/$SD" -append "pie_sdio=0 ${EXTRA:-}" ${QEMU_ARGS:-}
