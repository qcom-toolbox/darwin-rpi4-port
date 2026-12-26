#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M15: put files on a copy of the Pi's XNU partition, with XNU itself in QEMU (its own HFS+ code also replays the
# journal if the Pi was switched off without shutting down), and list what changed. See build/pi-root-update.ps1.
#   pi-root-update.sh prepare COPY.img TREE       (root, Ubuntu-26.04) TREE becomes a second partition, 64 MiB
#   pi-root-update.sh changes COPY.img OVERLAY.qcow2 OUT        writes OUT.idx and OUT.dat
# In between, in the other WSL distro, single-user mode on an overlay (qemu-img create -f qcow2 -F raw -b COPY.img ...):
# tests/qemu/pi-root-update-input.txt. Name the root in the boot arguments (EXTRA="-s rd=disk0s1"): there are two HFS+
# partitions now, and the kernel takes whichever turns up first.
set -euo pipefail
MB=28000 U=64
HFSPLUS=${HFSPLUS:-/root/opt/libdmg-hfsplus/bin/hfsplus}
case $1 in
prepare)
	copy=$2 tree=$3
	[ "$(stat -c %s "$copy")" -ge $(((MB + 1) * 1048576)) ]
	w=$(mktemp -d); trap 'rm -rf "$w"' EXIT
	truncate -s ${U}M "$w/update.hfs"; mkfs.hfsplus -v PiUpdate "$w/update.hfs" >/dev/null
	"$HFSPLUS" "$w/update.hfs" addall "$tree" / >"$w/log" 2>&1 || { tail -5 "$w/log"; exit 1; }
	fsck.hfsplus -fn "$w/update.hfs" 2>&1 | grep -q "Volume header needs minor repair\|appears to be OK"
	truncate -s 1M "$w/head"
	printf 'label: dos\nstart=2048, size=%d, type=af\nstart=%d, size=%d, type=af\n' $((MB * 2048)) $(((MB + 1) * 2048)) $((U * 2048)) >"$w/parts"
	truncate -s $(((MB + 1 + U) * 1048576)) "$w/table"; sfdisk -q "$w/table" <"$w/parts"
	dd if="$w/table" of="$copy" bs=1M count=1 conv=notrunc status=none
	dd if="$w/update.hfs" of="$copy" bs=1M seek=$((MB + 1)) conv=notrunc status=none
	sfdisk -l "$copy" | tail -2 ;;
changes)
	python3 - "$2" "$3" "$4" "${QEMU_IMG:-qemu-img}" $MB <<'P'
import hashlib, json, subprocess, sys
copy, overlay, out, tool, mb = sys.argv[1:]
first, end, step = 1 << 20, (int(mb) + 1) << 20, 1 << 20
places = json.loads(subprocess.check_output([tool, "map", "-f", "qcow2", "--output=json", overlay]))
n = total = 0
with open(copy, "rb") as a, open(overlay, "rb") as b, open(out + ".idx", "w", newline="\n") as idx, open(out + ".dat", "wb") as dat:
    for p in places:
        if p["depth"] or not p["present"] or p["start"] >= end:
            continue
        for at in range(p["start"], min(p["start"] + p["length"], end), step):
            size = min(step, p["start"] + p["length"] - at)
            a.seek(at); old = a.read(size)
            if p["data"]:
                b.seek(p["offset"] + at - p["start"]); new = b.read(size)
            else:
                new = bytes(size)
            assert len(old) == len(new) == size
            if old == new:
                continue
            assert at >= first, "the partition table changed"
            idx.write(f"{at - first} {size} {hashlib.sha256(old).hexdigest()} {hashlib.sha256(new).hexdigest()}\n")
            dat.write(new); n += 1; total += size
print(n, "places,", total, "bytes")
P
	;;
esac
