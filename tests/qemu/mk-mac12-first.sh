#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M16: the first start and the first login of the XNU 12.6 image, in QEMU and written into a copy of it. LaunchServices
# registers every program then, in all languages, for root and again for the user, and checks the signatures: half an hour of
# a whole core on the Pi for 26.5 (DEVLOG 2026-12-23). Done once here, the Pi finds the databases ready.
#   wsl -d Ubuntu-26.04 -u root -- env IMAGE=pi12.img bash tests/qemu/mk-mac12-first.sh prepare     (copy: IMAGE's name-first.img)
#   wsl -d Ubuntu-26.04 -u root -- env OUT=/root/build/u2m bash tests/qemu/u2-share.sh 7300 &
#   wsl -d Ubuntu -- env IMAGE=pi12.img bash tests/qemu/mk-mac12-first.sh boot
#   wsl -d Ubuntu-26.04 -u root -- env IMAGE=pi12.img bash tests/qemu/mk-mac12-first.sh finish      (checks the copy)
# The image must log its user in by itself (mk-mac12-sd.sh with UPDATE). No network card: XNU writes down which card is en0,
# and the Pi's would become en1. BUNDLE needs the boot arguments rd=disk0s1 macos12=1 macgfx=1. "boot" takes the -fast
# QEMU: it only makes data here. The guest shuts itself down when Finder runs and LaunchServices has nothing left to do.
set -euo pipefail
cd "$(dirname "$0")/../.."
OUT=${OUT:-/root/build/u2m} IMAGE=${IMAGE:-mac12.img} MB=${MB:-20000} BUNDLE=${BUNDLE:-m12n.bundle}
N=${IMAGE%.img}-first.img
case "${1:-}" in
prepare)
	cp --sparse=always "$OUT/$IMAGE" "$OUT/$N"; truncate -s 32G "$OUT/$N"; chmod a+rw "$OUT/$N"; ls -las "$OUT/$N" ;;      # QEMU: a power of two
boot)
	T=$(mktemp -d); trap 'rm -r "$T"' EXIT; : >"$T/none"
	cat >"$T/in" <<'I'
caffeinate -dis & b() { ps -axo pcpu,comm | awk '/\/(lsd|iconservicesagent|fontworker|UserAccountUpdater)$/ && $1 > 10' | grep -c .; }
n=0; while [ $n -lt 6 ]; do sleep 20; if pgrep -xq Finder && [ "$(b)" = 0 ]; then n=$((n+1)); else n=0; fi; done; echo LOGIN DONE; uptime
sync; shutdown -h now
I
	QEMU=${QEMU:-$HOME/opt/qemu-v11.1.4/bin/qemu-system-aarch64-fast} SD=$N SNAPSHOT=off BUNDLE=$BUNDLE PIE_RASPI4B_4GB=1 \
		EXPECT=$T/none EXTRA="panic_on_crash_disabled=1 macgpu=0 pieboot.fbsize=1280,720 ${EXTRA:-}" INPUT=$T/in INPUT_WAIT='root# ' INPUT_GAP=7000 INPUT_END='CPU halted' \
		QEMU_ARGS="-no-reboot ${QEMU_ARGS:-}" bash tests/qemu/run-u2.sh "${SECONDS_MAX:-7200}" ;;
finish)
	L=$(losetup --show -f -o 1048576 --sizelimit $((MB * 1048576)) "$OUT/$N"); trap 'losetup -d "$L"' EXIT
	# fsck looks at the structure only. Bit 8 of the volume header's attributes says whether it was unmounted.
	[ $((0x$(dd if="$L" bs=1 skip=1030 count=1 status=none | od -An -tx1 | tr -d ' ') & 1)) = 1 ] || { echo "$N was not shut down: start again with prepare" >&2; exit 1; }
	fsck.hfsplus -fn "$L" >"$OUT/mac12-first-fsck.log" 2>&1 || true
	grep '^   ' "$OUT/mac12-first-fsck.log" | grep -vE 'Executing fsck_hfs|The volume name is|Volume header needs minor repair' &&
		{ echo "not clean: was it shut down?" >&2; exit 1; }
	grep -q 'Checking volume information' "$OUT/mac12-first-fsck.log" || { echo "fsck did not finish" >&2; exit 1; }
	echo "ok: $OUT/$N is clean" ;;
*)	sed -n '3,13p' "$0"; exit 2 ;;
esac
