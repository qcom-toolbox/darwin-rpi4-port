#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# A complete root of XNU 12.6 (21G115), with its GUI, from the OWNER'S OWN image, for a kernel started with macos12=1.
# The counterpart of mk-u3-sd.sh and mk-u3-gui.sh for XNU 26.5; docs/DEVLOG.md (2026-12-26) says what is different.
#   wsl -d Ubuntu-26.04 -u root -- bash tests/qemu/mk-mac12-sd.sh
# N: folder with os/ dsc/ (as for mk-u3-sd.sh) and all/ (the whole system volume without other languages, other processors'
# caches, kexts of other machines; 7z x -snl -snld, log in x-all-*.log). TEXT=1: without WindowServer and login window.
# ALL=N/full: the same with all languages, dictionaries, voices, perl and manual pages (logs x-full-*.log), for the Pi.
# IMAGE: name of the file made in OUT. Overlays (qemu-img create -b) of an image that is made anew are lost.
# owners.txt in N gives the services their folders back, which unpacking made root's:
#   7z l -slt SYSTEM.apfs System/Library/Templates/Data | python3 tools/mac_owners.py list >owners.txt
# UPDATE=folder of build/pi-update-tree.sh: network, remote login with a key, automatic login, as on the Pi's XNU 26.5.
# GPU=1: for a Pi whose GPU draws: transparency and animations stay on. Without it they are off, the processor draws then.
# Apple's files and the image stay outside the repository.
set -euo pipefail
REPO=$(cd "$(dirname "$0")/../.." && pwd)
N=${N:-/root/build/mac12}
OUT=${OUT:-/root/build/u2m}
USERFILE=${USERFILE:-$REPO/tests/qemu/test-user.txt}
HFSPLUS=${HFSPLUS:-/root/opt/libdmg-hfsplus/bin/hfsplus}
PICTURE=${PICTURE:-$N/desktop.jpg}        # stands in for XNU's own desktop picture (93 MB, HEVC, decoded by the CPU)
ALL=${ALL:-$N/all}
IMAGE=${IMAGE:-mac12.img}
MB=${MB:-18000}
UPDATE=${UPDATE:-}
export GPU=${GPU:-}
T=$N/os/System/Library/Templates/Data
LIB=System/Library
make -s -C "$REPO/userland/wsnogpu"; make -s -C "$REPO/userland/growfs" growfs; make -s -C "$REPO/userland/m8-init" launchd-u3

# A staging tree of hard links: no data is copied twice, and the unpacked files stay as they are.
R=$N/stage; rm -rf "$R"; cp -al "$ALL" "$R"
for d in bin sbin; do cp -al "$N/os/$d" "$R/"; done
rm -rf "$R/Library" "$R/private"; cp -al "$T/Library" "$R/Library"; cp -al "$T/private" "$R/private"
cp -al "$T/Applications/." "$R/Applications/"; cp -al --remove-destination "$T/usr/." "$R/usr/"
find "$R" -name '*:com.apple.*' -delete               # what 7z writes next to compressed files; only this copy's names
# 7z -snl puts its output directory in front of absolute link targets, and leaves out links that lead through other links.
for d in "$N/all" "$ALL" "$N/os"; do
	find "$R" -type l -lname "$d/*" -print0 | while IFS= read -r -d '' l; do t=$(readlink "$l"); ln -sfn "${t#"$d"}" "$l"; done
done
sed -n 's/^ERROR: Dangerous link via another link was ignored : \(.*\) : \(.*\)$/\1\t\2/p' "$N"/x-all-*.log $([ "$ALL" = "$N/all" ] || ls "$N/x-$(basename "$ALL")"-*.log) | while IFS=$'\t' read -r l t; do
	case "$t" in "$LIB"/* | usr/* | Library/*) t=/$t ;; esac
	mkdir -p "$R/$(dirname "$l")"; ln -sfn "$t" "$R/$l"
done
# Not for this machine: kexts (but for the HID plug-ins that programs load), dictionaries of other languages
find "$R/$LIB/Extensions" -mindepth 1 -maxdepth 1 ! -name 'IOHIDFamily.kext' ! -name 'IOSurface.kext' -exec rm -rf {} +
[ "$ALL" != "$N/all" ] || find "$R/$LIB/LinguisticData" -mindepth 1 -maxdepth 1 -name 'RequiredAssets_*' ! -name '*_en.bundle' ! -name '*_root.bundle' -exec rm -rf {} +
# No System/Volumes/Preboot: CarbonCore registers "/" and that path as two volumes and aborts when they are one.
rm -rf "$R"/System/Volumes/*; mkdir -p "$R"/System/Volumes/{Data,VM,Update} "$R"/{dev,Volumes,cores,Users,opt}
for l in etc var tmp; do ln -sfn private/$l "$R/$l"; done
rm -f "$R/private/etc/localtime"; ln -s /var/db/timezone/zoneinfo/US/Pacific "$R/private/etc/localtime"
rm -rf "$R/usr/share/zoneinfo"; ln -s /var/db/timezone/zoneinfo "$R/usr/share/zoneinfo"
mkdir -p "$R"/private/var/{run,tmp,root,db}; chmod 1777 "$R/private/tmp" "$R/private/var/tmp"
install -D -m 755 "$REPO/userland/m8-init/launchd-u3" "$R/usr/appleinternal/sbin/launchd.pie"
# The EndpointSecurity boot task must succeed or launchd panics, and without Apple's kext it cannot. Its daemon is not used.
ln -sfn ../bin/true "$R/usr/libexec/endpointsecurityd"
mkdir -p "$R/$LIB/dyld"
for f in "$N/dsc/$LIB"/dyld/dyld_shared_cache_arm64e*; do case "$f" in *:* | *.map) ;; *) ln "$f" "$R/$LIB/dyld/" ;; esac; done

# The console: at the speed of the serial line, root logged in without a password. A development setting.
E=$R/private/etc/gettytab; cp "$E" "$E.new"; rm "$E"
{ printf '# darwin-rpi4-port: the console at the speed of the serial line, root without a password\npie|std.9600:\\\n\t:np:sp#115200:al=root:\n\n'; cat "$E.new"; } >"$E"; rm "$E.new"
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT; mkdir "$W/plists"
put() { rm -f "$R/$2"; install -D -m "${3:-644}" "$1" "$R/$2"; }        # a new file: the old one is a hard link
cat >"$W/disabled" <<'P'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>com.apple.getty</key><false/>
</dict></plist>
P
[ ! -f "$UPDATE/authorized_keys" ] || sed -i 's|^</dict>|<key>com.openssh.sshd</key><false/>\n&|' "$W/disabled"
put "$W/disabled" private/var/db/com.apple.xpc.launchd/disabled.plist

# launchd's services: without what cannot work here or costs too much; WindowServer with userland/wsnogpu.
cat "$REPO"/tests/qemu/u3-services-off{,-12}.txt >"$W/off"
KEEP=(); [ -n "${TEXT:-}" ] || KEEP=(--keep WindowServer --keep loginwindow)
X=$LIB/xpc/launchd.plist; D=$R/$LIB/LaunchDaemons
python3 "$REPO/tools/launchd_off.py" --any-version "${KEEP[@]}" "$W/off" "$N/os/$X" --files | while IFS= read -r f; do rm -f "$R$f"; done
python3 "$REPO/tools/launchd_off.py" --any-version "${KEEP[@]}" --env WindowServer DYLD_INSERT_LIBRARIES=/usr/local/lib/wsnogpu.dylib \
	--plists "$W/plists" "$W/off" "$N/os/$X" "$W/launchd.plist"
put "$W/launchd.plist" "$X"
[ -n "${TEXT:-}" ] || for f in "$W"/plists/*; do put "$f" "$LIB/LaunchDaemons/$(basename "$f")"; done
sed 's/#.*//' "$REPO/tests/qemu/u3-agents-off.txt" | awk 'NF { print $1 }' | while read -r a; do rm -f "$R/$LIB/LaunchAgents/com.apple.$a.plist"; done
install -D -m 755 -t "$R/usr/local/lib" "$REPO"/userland/wsnogpu/{wsnogpu,cisw}.dylib
if [ -f "$PICTURE" ]; then
	rm -f "$R/$LIB/CoreServices/DefaultDesktop.heic"; put "$PICTURE" "$LIB/CoreServices/DefaultDesktop.heic"
fi

# Settings: as in mk-u3-gui.sh, where the reasons are
: >"$W/empty"; put "$W/empty" private/var/db/.AppleSetupDone
python3 - "$R/Library/Preferences" <<'P'
import plistlib, sys, os
def put(name, d):
    p = os.path.join(sys.argv[1], name)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    if os.path.lexists(p): os.remove(p)
    plistlib.dump(d, open(p, "wb"))
put(".GlobalPreferences.plist", {"AppleLanguages": ["en-US"], "AppleLocale": "en_US", "NSAutomaticWindowAnimationsEnabled": bool(os.environ.get("GPU")),
	"CAEnableIOSurfaceCompression": False, "CAEnableFramebufferCompression": False})  # the software compositor takes plain BGRA only
if not os.environ.get("GPU"): put("com.apple.universalaccess.plist", {"reduceTransparency": True, "reduceMotion": True})
put("com.apple.finder.plist", {"NewWindowTarget": "PfHm"})
put("com.apple.screensaver.plist", {"idleTime": 0, "loginWindowIdleTime": 0})
put("SystemConfiguration/com.apple.DiskArbitration.diskarbitrationd.plist", {"DADisableUnreadableNotification": True})
P
tr -d '\r' <"$REPO/userland/rc.server" >"$W/rc.server"; put "$W/rc.server" private/etc/rc.server 755
python3 "$REPO/tools/mac_user.py" "$T" "$USERFILE" "$W/user" $([ ! -f "$PICTURE" ] || echo "$PICTURE"); cp -a --remove-destination "$W/user/." "$R/"
if [ -n "$UPDATE" ]; then          # what userland/update/install.sh does on a running system
	(cd "$UPDATE/root" && find . -type f) | while IFS= read -r f; do
		f=${f#./}; m=644; case /$f in */bin/* | */sbin/* | */libexec/*) m=755 ;; */kcpassword) m=600 ;; esac
		put "$UPDATE/root/$f" "$f" $m
	done
	user=$(cut -d: -f1 "$USERFILE" | tr -d '\r\n')
	[ ! -f "$UPDATE/authorized_keys" ] || { install -d -m 700 "$R/Users/$user/.ssh"; put "$UPDATE/authorized_keys" "Users/$user/.ssh/authorized_keys" 600; }
	[ ! -f "$UPDATE/login" ] || python3 - "$R/Library/Preferences/com.apple.loginwindow.plist" "$(cat "$UPDATE/login")" <<'P'
import os, plistlib, sys
d = plistlib.load(open(sys.argv[1], "rb")) if os.path.exists(sys.argv[1]) else {}
if os.path.lexists(sys.argv[1]): os.remove(sys.argv[1])       # a hard link
plistlib.dump({**d, "autoLoginUser": sys.argv[2]}, open(sys.argv[1], "wb"))
P
fi
# The other systems on the Pi's drive are not mounted by themselves; "diskutil mount disk0s4" does it, for reading only.
printf 'LABEL=%s none hfs ro,noauto\n' U3Root M9Root >"$W/fstab"; put "$W/fstab" private/etc/fstab
put "$REPO/userland/growfs/growfs" usr/local/sbin/growfs 755           # the volume grows to its partition on the Pi
du -sm "$R"; find "$R" | wc -l; [ -z "${STAGE_ONLY:-}" ] || exit 0

SD=$OUT/$IMAGE; NEW=$SD.new; rm -f "$NEW"; truncate -s $(((MB + 1) * 1048576)) "$NEW"
printf 'label: dos\nstart=2048, size=%d, type=af\n' $((MB * 2048)) | sfdisk -q "$NEW"
L=$(losetup --show -f -o 1048576 --sizelimit $((MB * 1048576)) "$NEW"); trap 'losetup -d "$L"; rm -rf "$W"' EXIT
mkfs.hfsplus -J -v Monterey "$L" >/dev/null
"$HFSPLUS" -s clone_link -m no "$L" addall "$R" / >"$OUT/mac12-addall.log" 2>&1 || { tail -5 "$OUT/mac12-addall.log"; exit 1; }
[ ! -f "$N/owners.txt" ] || python3 "$REPO/tools/hfs_owners.py" "$L" "$N/owners.txt"
python3 "$REPO/tools/hfs_restrict.py" "$L" --system
python3 "$REPO/tools/hfs_restrict.py" "$L" dyld_shared_cache_arm64e
fsck.hfsplus -fn "$L" >"$OUT/mac12-fsck.log" 2>&1 || true              # see mk-u3-sd.sh about the "minor repair" line
grep '^   ' "$OUT/mac12-fsck.log" | grep -vE 'Executing fsck_hfs|The volume name is|Volume header needs minor repair' &&
	{ echo "the image has file system errors ($OUT/mac12-fsck.log)" >&2; exit 1; }
grep -q 'Checking volume information' "$OUT/mac12-fsck.log" || { echo "fsck did not finish" >&2; exit 1; }
sync "$NEW"; chmod a+rw "$NEW"; mv "$NEW" "$SD"; ls -las "$SD"
