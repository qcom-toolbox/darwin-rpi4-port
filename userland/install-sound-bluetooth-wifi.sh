#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# On the Pi, as root: sound, Bluetooth and the Wi-Fi menu for the system that runs. The files come from files.tar next to it
# (build/pi-extras.sh makes both).
#   install.sh          checks only
#   install.sh write    installs; the boot jobs start at the next boot
#   install.sh back     takes everything out again; what was there before is put back
cd "$(dirname "$0")" || exit 1
KEEP=/var/root/pie-extras-before; T=/private/var/tmp/pie-extras.$$
stop() { echo "STOP: $1"; rm -rf "$T"; exit 1; }
[ "$(id -u)" = 0 ] || stop "not root"
[ -x /usr/local/sbin/pie-kextload ] || stop "this is not one of our systems"
mkdir -m 700 "$T" && tar -xf files.tar -C "$T" || stop "files.tar"
(cd "$T" && shasum -a 256 -c SUMS >/dev/null 2>&1) || stop "a file did not arrive whole"
things() { sed 's/#.*//' "$T/THINGS"; }      # one thing (a file or a bundle) per line
state() {
	things | while read -r p; do
		[ -n "$p" ] || continue
		if [ ! -e "/$p" ]; then echo "  missing    /$p"; elif diff -r "$T/root/$p" "/$p" >/dev/null 2>&1; then echo "  installed  /$p"; else echo "  different  /$p"; fi
	done
}
echo "$(sw_vers -productVersion) ($(sw_vers -buildVersion)), free: $(df -h / | awk 'NR == 2 { print $4 }')"
case $1 in
write)
	[ -d $KEEP ] || { mkdir -m 700 $KEEP && : >$KEEP/NEW && things | while read -r p; do
		[ -n "$p" ] || continue
		if [ -e "/$p" ]; then mkdir -p "$KEEP/root/$(dirname "$p")" && cp -Rp "/$p" "$KEEP/root/$p"; else echo "$p" >>$KEEP/NEW; fi
	done; } || stop "keeping the old files"
	things | while read -r p; do
		[ -n "$p" ] || continue
		d=/$(dirname "$p"); [ -d "$d" ] || { mkdir -p "$d" && chmod 755 "$d"; } || exit 1
		rm -rf "/$p.new" && cp -R "$T/root/$p" "/$p.new" && chown -R root:wheel "/$p.new" && chmod -R u=rwX,go=rX "/$p.new" || exit 1
		rm -rf "/$p.old"; [ ! -e "/$p" ] || mv "/$p" "/$p.old" || exit 1
		mv "/$p.new" "/$p" && rm -rf "/$p.old" || exit 1
	done || stop "writing"
	sync; state; echo "INSTALLED" ;;
back)
	[ -f $KEEP/NEW ] || stop "nothing kept in $KEEP"
	things | while read -r p; do
		[ -n "$p" ] || continue
		if grep -qxF "$p" $KEEP/NEW; then rm -rf "/$p"; elif [ -e "$KEEP/root/$p" ]; then rm -rf "/$p" && cp -Rp "$KEEP/root/$p" "/$p"; fi
	done
	sync; state; echo "AS BEFORE, from the next start on" ;;
*) state; echo "CHECKED, nothing written" ;;
esac
rm -rf "$T"
