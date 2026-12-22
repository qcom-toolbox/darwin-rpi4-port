#!/usr/bin/env bash
# M12 U2: boot the image of tests/qemu/mk-u2-sd.sh (Apple's dyld, cache and programs) on raspi4b.
#   wsl -d Ubuntu-26.04 -u root -- bash tests/qemu/u2-share.sh 120 &     (shares the image)
#   wsl -d Ubuntu -- bash tests/qemu/run-u2.sh [seconds]
# snapshot=on: guest writes go to a temporary file, so the image stays as built.
set -euo pipefail
cd "$(dirname "$0")/../.."
U=${U2_DIR:-/mnt/wsl/u2}
for _ in 1 2 3 4 5 6 7 8 9 10; do [ -r "$U/sd.img" ] && break; sleep 1; done
[ -r "$U/sd.img" ] || { echo "no $U/sd.img (run tests/qemu/mk-u2-sd.sh in Ubuntu-26.04)" >&2; exit 2; }
exec bash tests/qemu/run-raspi4b.sh tests/qemu/U2-expected.txt "${1:-90}" -- -initrd "$U/${BUNDLE:-u2.bundle}" \
	-drive if=sd,format=raw,snapshot=on,file="$U/sd.img" -append "pie_sdio=0 ${EXTRA:-}"
