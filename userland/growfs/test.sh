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
refuses() { refuses_to "$1" grow "$T/old"; }
refuses_to() { local what=$1; shift; state >"$T/before"; if "$G" table "$I" "$@" >/dev/null 2>"$T/why"; then exit 1; fi; state | cmp - "$T/before"; ok "$what: $(cat "$T/why")"; }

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

# Room for another system: the file system of the last partition is smaller than the partition by now.
hfs() { # START SIZE: a new file system; its first and last megabyte are enough here
	rm -f "$T/v"; truncate -s "$2" "$T/v"; mkfs.hfsplus -J -v V "$T/v" >/dev/null
	head -c 1M "$T/v" | dd of="$I" bs=1M seek=$(($1 * 512)) oflag=seek_bytes conv=notrunc status=none
	tail -c 1M "$T/v" | dd of="$I" bs=1M seek=$(($1 * 512 + $(stat -c %s "$T/v") - 1048576)) oflag=seek_bytes iflag=fullblock conv=notrunc status=none
	rm "$T/v"
}
full=${pi/57344000/215857152}
image 120033041920 <<<"$full"; hfs 18581504 110518861824
refuses_to "a file system as large as its partition" split 3 "$T/old"
image 120033041920 <<<"$full"; hfs 18581504 70000M
sfdisk -d "$I" >"$T/a"; head -c 512 "$I" >"$T/first"; "$G" table "$I" >/dev/null; sfdisk -d "$I" | cmp - "$T/a"; ok "showing changes nothing"
refuses_to "FAT, active" split 1 "$T/old"; refuses_to "the last one itself" split 4 "$T/old"; [ ! -e "$T/old" ]
"$G" table "$I" split 3 "$T/old" | tail -2
cmp "$T/old" "$T/first"; ok "the old sector is kept"
sfdisk -d "$I" | sed 's/.*start= *//; s/, size= */ /; s/, type=/ /; s/, bootable//' | tail -4 >"$T/b"
printf '%s\n' "2048 2097152 c" "2099200 4194304 af" "161941504 72497152 af" "18581504 143360000 af" | cmp - "$T/b"; ok "3 behind 4, no gap, 1 and 2 as before"
sfdisk -V "$I" >/dev/null; ok "sfdisk finds no mistake"
"$G" table "$I" >/dev/null; ok "the new table can be read"
"$G" table "$I" back "$T/old"; cmp <(head -c 512 "$I") "$T/first"; ok "and back"
head -c 512 /dev/zero >"$T/zero"; refuses_to "a kept sector that is none" back "$T/zero"
{ printf X; tail -c +2 "$T/first"; } >"$T/other"; refuses_to "one from another drive" back "$T/other"
rm "$T/old"; printf 'H-' | dd of="$I" bs=1 seek=$((18581504 * 512 + 1024)) conv=notrunc status=none; refuses_to "no file system" split 3 "$T/old"
printf 'H+' | dd of="$I" bs=1 seek=$((18581504 * 512 + 1024)) conv=notrunc status=none
printf '\0' | dd of="$I" bs=1 seek=$(((18581504 + 143360000) * 512 - 1024)) conv=notrunc status=none; refuses_to "no second header" split 3 "$T/old"

# putimage: a 40 MB image with data, holes and an odd end behind a first megabyte, into a "partition" full of other data
gcc -O1 -g -Wall -fsanitize=address,undefined -o "$T/putimage" putimage.c
P=$T/putimage D=$T/part S=$T/stream; export ASAN_OPTIONS=detect_leaks=0	# it ends right after its one job
{ head -c 1M /dev/zero; head -c 5M /dev/urandom; head -c 3M /dev/zero; head -c 100000 /dev/urandom; head -c 20M /dev/zero; head -c 3000000 /dev/urandom; } >"$T/image"; truncate -s 41M "$T/image"
head -c 48M /dev/urandom >"$D"; sha256sum "$D" >"$T/before"; cp "$D" "$T/old"
python3 -I ../../tools/image_stream.py "$T/image" 1048576 >"$S"; [ "$(stat -c %s "$S")" -lt 10000000 ]; ok "zeros are not sent"
python3 -I ../../tools/image_stream.py "$T/image" 1048576 40 | cmp - "$S"; python3 -I ../../tools/image_stream.py "$T/image" 0 33 >"$T/s"
head -c 33M /dev/urandom >"$T/p"; "$P" "$T/p" write <"$T/s" | grep -q 'SYSTEM WRITTEN'; cmp "$T/p" <(head -c 33M "$T/image"); ok "a length of its own"
same() { sha256sum -c --quiet "$T/before"; }
"$P" "$D" <"$S" | grep -q 'CHECKED, nothing written'; same; ok "putimage: checking writes nothing"
"$P" "$D" write <"$S" | grep -q 'SYSTEM WRITTEN'; cmp -n 41943040 "$D" <(tail -c +1048577 "$T/image"); ok "written: the same as the image"
cmp <(tail -c +41943041 "$D") <(tail -c +41943041 "$T/old"); ok "nothing behind it changed"
wrong() { if "$P" "$D" write <"$2" >/dev/null 2>"$T/why"; then exit 1; fi; ok "$1: $(cat "$T/why")"; }
head -c 6000000 "$S" >"$T/s"; wrong "a stream that breaks off" "$T/s"
head -c -60 "$S" >"$T/s"; wrong "only its end is missing" "$T/s"
cp "$S" "$T/s"; printf X | dd of="$T/s" bs=1 seek=3000000 conv=notrunc status=none; wrong "a changed byte" "$T/s"
truncate -s 39M "$D"; sha256sum "$D" >"$T/before"; wrong "a partition too small" "$S"; same
wrong "something else" "$T/image"; same
rm -r "$T"
echo "growfs and putimage: PASS, $n checks"
