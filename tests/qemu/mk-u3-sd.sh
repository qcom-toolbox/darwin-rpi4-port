#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M12 U3 in QEMU: an HFS+ root with the real XNU layout, from the OWNER'S OWN XNU 26.5 image:
# all of /bin, /sbin, /usr/bin, /usr/sbin, /usr/libexec, /usr/lib, the launchd property lists, and
# /private from Apple's template of the Data volume. Two first processes, chosen by boot argument:
#   launchdsuffix=pie   our static init, which runs Apple's /bin/sh on the console
#   (nothing)           Apple's /sbin/launchd
#   wsl -d Ubuntu-26.04 -u root -- bash tests/qemu/mk-u3-sd.sh
# STAGE: a folder on the same file system as OS, if OUT is on another. XNU 12: OS, DSC, OUT, STAGE and CACHE.
# FULL=1: a root for the normal (multi-user) boot, u3-full.img: also CoreServices, Frameworks and
# PrivateFrameworks without pictures, translations and models (FW, see docs/DEVLOG.md), and Apple's own
# com.apple.getty switched on, with root logged in automatically. A development setting: no password.
# Afterwards tests/qemu/mk-u3-firstboot.sh lets the services build their databases once, in QEMU.
# Apple's files and the image stay outside the repository (OUT, in WSL).
set -euo pipefail
REPO=$(cd "$(dirname "$0")/../.." && pwd)
OS=${OS:-/root/build/m12/os265u3}          # 7z x -snl -snld of the OS image (list in docs/DEVLOG.md)
DSC=${DSC:-/root/build/m12/dsc265/System/Library/dyld}
OUT=${OUT:-/root/build/u2}
FW=${FW:-/root/build/m12/os265fw}
SL=${SL:-/root/build/m12/os265sl}
CACHE=${CACHE:-/System/Cryptexes/OS/System/Library/dyld}   # where XNU 13+ has it; XNU 12: /System/Library/dyld
HFSPLUS=${HFSPLUS:-/root/opt/libdmg-hfsplus/bin/hfsplus}
T=$OS/System/Library/Templates/Data
make -s -C "$REPO/userland/m8-init" launchd-u3

# 7z -snl puts its output directory in front of absolute link targets: undo that.
find "$OS" -type l -lname "$OS/*" -print0 | while IFS= read -r -d '' l; do
	t=$(readlink "$l"); ln -sfn "${t#"$OS"}" "$l"
done

# A staging tree of hard links on the same file system: no data is copied twice.
R=${STAGE:-$OUT}/u3-stage${FULL:+-full}; rm -rf "$R"; mkdir -p "$R"
# No System/Volumes/Preboot: CarbonCore registers "/" and that path as two volumes, and aborts when both are the
# same one (init_featureflags at boot did, and then every program read the feature flags from their files).
mkdir -p "$R"/{dev,Volumes,cores,Users,Applications,opt,usr/share,System/Library,System/Volumes/{Data,VM,Update}}
cp -al "$OS/bin" "$OS/sbin" "$R/"
cp -al "$OS"/usr/{bin,sbin,libexec,lib} "$R/usr/"
cp -al "$OS"/usr/share/{terminfo,zsh} "$R/usr/share/"
cp -al "$OS"/System/Library/{LaunchDaemons,CoreServices,Filesystems,Sandbox,xpc} "$R/System/Library/"
cp -al "$T/private" "$R/private"
cp -al "$T/Library" "$R/Library"
for l in etc var tmp; do ln -s private/$l "$R/$l"; done
rm -f "$R/private/etc/localtime"; ln -s /var/db/timezone/zoneinfo/US/Pacific "$R/private/etc/localtime"
rm -f "$R/usr/share/zoneinfo"; ln -s /var/db/timezone/zoneinfo "$R/usr/share/zoneinfo"
mkdir -p "$R/private/var/run" "$R/private/var/tmp" "$R/private/var/root"; chmod 1777 "$R/private/tmp" "$R/private/var/tmp"
install -D -m 755 "$REPO/userland/m8-init/launchd-u3" "$R/usr/appleinternal/sbin/launchd.pie"
C=$R$CACHE; mkdir -p "$C"
for f in "$DSC"/dyld_shared_cache_arm64e*; do
	case "$f" in *:*|*.map) continue ;; esac        # .atlas: without it logd_helper reads the whole cache at each boot
	ln "$f" "$C/" 2>/dev/null || cp "$f" "$C/"
done
# dyld's boot stage (libignition) needs an APFS Preboot volume and fails without it (error 25). dyld then
# falls back to the cache in /System/Library/dyld (dyld source, CacheFinder).
[ "$CACHE" = /System/Library/dyld ] || ln -s ../Cryptexes/OS/System/Library/dyld "$R/System/Library/dyld"
if [ -n "${FULL:-}" ]; then
	for d in CoreServices Frameworks PrivateFrameworks; do cp -al --remove-destination "$FW/System/Library/$d" "$R/System/Library/"; done
	# Half of these files are Siri's dialogue templates and Ruby: not needed for a login prompt, and
	# hfsplus takes longer per file the more there are. (The stage holds hard links: FW keeps its files.)
	find "$R"/System/Library/PrivateFrameworks -type f -path '*.cat/*.bin' -delete
	rm -rf "$R/System/Library/Frameworks/Ruby.framework"
	# The small folders of /System/Library (OpenDirectory, UserEventPlugins, Security ...: list in
	# docs/DEVLOG.md 2026-12-23). Not here: /usr/lib of the system cryptex (LZBITMAP, which 7z cannot
	# read); loginwindow needs its libLaunchServicesSupport.dylib.
	cp -al "$SL/System/Library/." "$R/System/Library/"
	# /usr/share: above all icu, without which CFNumberFormatterCreate returns NULL and opendirectoryd dies.
	cp -al --remove-destination "$SL/usr/share/." "$R/usr/share/"
	# launchd takes com.apple.getty from its cache (/System/Library/xpc/launchd.plist): getty std.9600
	# console. So change what std.9600 means, by an entry before Apple's.
	E=$R/private/etc/gettytab; cp "$E" "$E.new"; rm "$E"
	{ printf '# darwin-rpi4-port: the console at the speed of the serial line, root without a password\npie|std.9600:\\\n\t:np:sp#115200:al=root:\n\n'; cat "$E.new"; } >"$E"; rm "$E.new"
	# Services that cannot work here, or cost too much, are left out: list and reasons in the file.
	OFF=$REPO/tests/qemu/u3-services-off.txt; X=$R/System/Library/xpc/launchd.plist
	python3 "$REPO/tools/launchd_off.py" "$OFF" "$X" --files | while IFS= read -r f; do rm -f "$R$f"; done
	python3 "$REPO/tools/launchd_off.py" "$OFF" "$X" "$X.new"; mv -f "$X.new" "$X"
	mkdir -p "$R/private/var/db/com.apple.xpc.launchd"
	cat >"$R/private/var/db/com.apple.xpc.launchd/disabled.plist" <<'P'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>com.apple.getty</key><false/>
</dict></plist>
P
fi
du -sh "$R"; find "$R" | wc -l

# The file system goes straight into partition 1 of the card image. -J: fsck_hfs (a launchd boot task)
# freezes the volume, which the HFS+ driver allows only with a journal.
if [ -n "${FULL:-}" ]; then SD=$OUT/u3-full.img; MB=${MB:-12000}; else SD=$OUT/u3-sd.img; MB=${MB:-8000}; fi
NEW=$SD.new
rm -f "$NEW"; truncate -s 16G "$NEW"
printf 'label: dos\nstart=2048, size=%d, type=af\n' $((MB * 2048)) | sfdisk -q "$NEW"
L=$(losetup --show -f -o 1048576 --sizelimit $((MB * 1048576)) "$NEW"); trap 'losetup -d "$L"' EXIT
mkfs.hfsplus -J -v U3Root "$L" >/dev/null
"$HFSPLUS" -s clone_link -m no "$L" addall "$R" / >"$OUT/u3-addall.log" 2>&1 || { tail -5 "$OUT/u3-addall.log"; exit 1; }
python3 "$REPO/tools/hfs_restrict.py" "$L" --system       # SIP flags, as on XNU; see the tool for who asks
python3 "$REPO/tools/hfs_restrict.py" "$L" dyld_shared_cache_arm64e
# On a journaled volume, even an empty one, the Linux checker always reports one "minor repair" of the
# volume header, also after it has repaired it. Accept that line only; anything else is a real problem.
fsck.hfsplus -fn "$L" >"$OUT/u3-fsck.log" 2>&1 || true
grep '^   ' "$OUT/u3-fsck.log" | grep -vE 'Executing fsck_hfs|The volume name is|Volume header needs minor repair' &&
	{ echo "the image has file system errors ($OUT/u3-fsck.log)" >&2; exit 1; }
grep -q 'Checking volume information' "$OUT/u3-fsck.log" || { echo "fsck did not finish" >&2; exit 1; }
sync "$NEW"; chmod a+r "$NEW"; mv "$NEW" "$SD"; ls -las "$SD"

# PI=1: also the real Pi's version. The USB drive keeps partitions 1-3 and gets this root as partition 4,
# so the bundle names disk0s4 (disk0 as long as no SD card is in the Pi) and starts launchd in
# single-user mode. pi4-sd.img has the drive's exact layout; root for the drive: $PIROOT.
if [ -n "${PI:-}" ]; then
	losetup -d "$L"; trap - EXIT
	bash "$REPO/tests/qemu/mk-u3-pi.sh"
fi
