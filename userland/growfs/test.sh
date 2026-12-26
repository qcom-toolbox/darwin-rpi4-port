#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Tries "growfs table" on the PC, on empty image files with tables of sfdisk. The file system's part needs the Pi's kernel.
set -euo pipefail
cd "$(dirname "$0")"
T=$(mktemp -d); I=$T/disk.img; n=0
ok() { n=$((n + 1)); echo "ok   $1"; }
gcc -O1 -g -Wall -fsanitize=address,undefined -o "$T/growfs" growfs.c
G=$T/growfs
image() { rm -f "$I" "$T/old"; truncate -s "$1" "$I"; sfdisk -q "$I"; }
# the images are empty behind the table: its first megabyte and the space the file takes show any write
state() { head -c 1M "$I" | sha256sum; stat -c '%s %b' "$I"; }
refuses() { state >"$T/before"; if "$G" table "$I" grow "$T/old" >/dev/null 2>"$T/why"; then exit 1; fi; state | cmp - "$T/before"; ok "$1: $(cat "$T/why")"; }

# the Pi's drive: 120033041920 bytes, not a whole number of megabytes
pi='label: dos
start=2048, size=2097152, type=c
start=2099200, size=4194304, type=af
start=6293504, size=12288000, type=af
start=18581504, size=57344000, type=af'
image 120033041920 <<<"$pi"
sfdisk -d "$I" >"$T/a"; head -c 512 "$I" >"$T/first"
"$G" table "$I" >/dev/null; sfdisk -d "$I" | cmp - "$T/a"; ok "showing changes nothing"
"$G" table "$I" grow "$T/old" | tail -1
cmp "$T/old" "$T/first"; ok "the old sector is kept"
sfdisk -d "$I" | sed 's/size= *215857152/size=    57344000/' | cmp - "$T/a"; ok "only the length of the last entry differs"
sfdisk -V "$I" >/dev/null; ok "sfdisk finds no mistake"
dd if="$T/old" of="$I" conv=notrunc status=none; sfdisk -d "$I" | cmp - "$T/a"; ok "and back"
refuses "the file for the old sector is there already"
rm "$T/old"; "$G" table "$I" grow "$T/old" >/dev/null; rm "$T/old"; refuses "a second time"

image 1G <<<$'label: dos\nstart=1050624, size=20480, type=af\nstart=2048, size=1048576, type=af'
"$G" table "$I" grow "$T/old" | grep -q '^partition 1: ' && ok "the last one on the drive, not in the table"
image 1G <<<$'label: dos\nstart=2048, size=20480, type=af\nstart=22528, size=20480, type=c'; refuses "FAT at the end"
image 1G <<<$'label: gpt\nstart=2048, size=20480'; refuses "GPT"
image 1G <<<$'label: dos\nstart=2048, size=20480, type=af'; truncate -s 8M "$I"; refuses "a partition larger than the drive"
rm -f "$I" "$T/old"; truncate -s 1G "$I"; refuses "no table"
rm -r "$T"
echo "growfs: PASS, $n checks"
