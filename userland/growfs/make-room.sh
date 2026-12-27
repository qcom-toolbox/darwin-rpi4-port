#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# On the Pi, as root, in XNU 26.5: room for a second system behind it (docs/M16-two-systems.md).
#   make-room.sh MIB SLOT            shows everything, changes nothing
#   make-room.sh MIB SLOT shrink     the running system's file system gets MIB long; nothing else changes
#   make-room.sh MIB SLOT split      its partition ends there; entry SLOT of the table becomes the space behind it. And
#                                    /etc/fstab: a volume named Monterey is not mounted by itself, and only for reading
#   make-room.sh MIB SLOT back       the old table again; after a restart: growfs volume / grow
# growfs lies next to this script. The old first sector is kept in /private/var/root/mbr-one-system.
PATH=/usr/bin:/bin:/usr/sbin:/sbin
G=$(dirname "$0")/growfs K=/private/var/root/mbr-one-system D=/dev/rdisk0
stop() { echo "STOP: $1"; exit 1; }
[ "$(id -u)" = 0 ] || stop "not root"
[ $# = 2 ] || [ $# = 3 ] || stop "make-room.sh MIB SLOT [shrink | split | back]"
[ -x "$G" ] || chmod 755 "$G" || stop "no growfs next to this script"             # a copy from Windows loses the mark
mount | grep -q '^/dev/disk0s4 on / (hfs' || stop "the running system is not on disk0s4"
mounted() { mount | grep -q "^/dev/disk0s$1 on "; }
"$G" volume / || stop "no answer from the file system"
mounted "$2" && echo "partition $2 is mounted; split unmounts it"
"$G" table $D || stop "the table cannot be read"
df -m / | tail -1
case $3 in
"") echo "CHECKED, nothing written" ;;
shrink)	"$G" volume / shrink "$1" && sync && "$G" volume / && echo "FILE SYSTEM SHRUNK" || stop "not shrunk" ;;
split)	! mounted "$2" || diskutil unmount "disk0s$2" || stop "partition $2 is in use"
	grep -qs '^LABEL=Monterey ' /etc/fstab || echo 'LABEL=Monterey none hfs ro,noauto' >>/etc/fstab || stop "/etc/fstab"
	"$G" table $D split "$2" $K && sync && "$G" table $D && echo "TABLE WRITTEN, restart" || stop "table not written" ;;
back)	"$G" table $D back $K && sync && echo "OLD TABLE BACK, restart" || stop "not written" ;;
*) stop "$3?" ;;
esac
