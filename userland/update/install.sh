#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Puts the files next to this script on the root "/" and changes single settings; run as root on the Pi itself (over
# ssh) or by XNU in QEMU on a copy of its partition (tests/qemu/pi-root-update.sh). Can be run again.
#   root/...              copied over "/", owned by root
#   authorized_keys       (if there) may log in as the first user over ssh; ssh is then switched on
#   login                 (if there) "name", with root/private/etc/kcpassword: logged in at boot without asking
cd "$(/usr/bin/dirname "$0")" || exit 1
set -e
B=/usr/libexec/PlistBuddy
setting() { # FILE KEY TYPE VALUE; ":" separates, so dots in a key are harmless
	$B -c "Set :$2 $4" "$1" >/dev/null 2>&1 || $B -c "Add :$2 $3 $4" "$1" >/dev/null
	/usr/bin/plutil -lint "$1"
}
(cd root && /usr/bin/find . -type d) | while IFS= read -r d; do [ -d "/$d" ] || { /bin/mkdir "/$d"; /usr/sbin/chown 0:0 "/$d"; /bin/chmod 755 "/$d"; }; done
# All files first beside their places, then owner and mode in one go, then into place one by one.
L=/private/tmp/update.list
(cd root && /usr/bin/find . -type f) | /usr/bin/sed 's/^\.//' >$L
each() { /usr/bin/sed 's/$/.new/' | /usr/bin/tr '\n' '\0' | /usr/bin/xargs -0 "$@"; }
while IFS= read -r f; do /bin/cp "root$f" "$f.new"; done <$L
each /usr/sbin/chown 0:0 <$L; each /bin/chmod 644 <$L
/usr/bin/grep -E '/(bin|sbin|libexec)/' $L | each /bin/chmod 755
if /usr/bin/grep -q '/kcpassword$' $L; then /usr/bin/grep '/kcpassword$' $L | each /bin/chmod 600; fi
while IFS= read -r f; do /bin/mv -f "$f.new" "$f"; echo "installed $f"; done <$L
/bin/rm $L
if [ -f login ]; then
	[ -f /private/etc/kcpassword ] && setting /Library/Preferences/com.apple.loginwindow.plist autoLoginUser string "$(/bin/cat login)"
fi
if [ -f authorized_keys ]; then
	h=$(/usr/bin/find /Users -mindepth 1 -maxdepth 1 -type d ! -name Shared ! -name '.*' | /usr/bin/head -1); o=$(/usr/bin/stat -f %u:%g "$h")
	[ -d "$h/.ssh" ] || /bin/mkdir "$h/.ssh"
	k=$h/.ssh/authorized_keys; [ -f "$k" ] || : >"$k"
	while IFS= read -r l; do /usr/bin/grep -qxF "$l" "$k" || echo "$l" >>"$k"; done <authorized_keys
	/usr/sbin/chown -R "$o" "$h/.ssh"; /bin/chmod 700 "$h/.ssh"; /bin/chmod 600 "$k"
	setting /private/var/db/com.apple.xpc.launchd/disabled.plist com.openssh.sshd bool false
	echo "ssh: on, keys: $(/usr/bin/wc -l <"$k")"
fi
/bin/sync
echo "update: DONE"
