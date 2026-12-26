#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M13: the root with XNU's GUI (WindowServer, login window, desktop), from the OWNER'S OWN XNU 26.5
# image. It is the root of FULL=1 tests/qemu/mk-u3-sd.sh (its staging tree must be there) plus the parts
# that need a screen, and the apps. Result: u3-gui.img, 28000 MiB.
#   wsl -d Ubuntu-26.04 -u root -- bash tests/qemu/mk-u3-gui.sh
# The folders below come from the image with 7z (lists and commands: docs/M13-macos-gui.md). Apple's files
# stay outside the repository (M12, OUT, in WSL).
set -euo pipefail
REPO=$(cd "$(dirname "$0")/../.." && pwd)
M12=${M12:-/root/build/m12}
OUT=${OUT:-/root/build/u2}
BASE=${BASE:-$OUT/u3-stage-full}
GUI=${GUI:-$M12/os265gui}                 # what the GUI programs read besides the shared cache
FONTS=${FONTS:-$M12/os265fonts}
ZBM=${ZBM:-$M12/os265zbm}                 # /usr/lib files that only the system cryptex has
HID=${HID:-$M12/os265hid}                 # IOHIDFamily's plug-in for programs (IOHIDLib)
APPS=${APPS:-$M12/os265apps}              # the apps, dictionaries and manual pages
CX=${CX:-$M12/os265cx2}                   # the rest of the system cryptex, after tools/decmpfs.py
APPCX=${APPCX:-$M12/os265app}             # the app cryptex (Safari), after tools/decmpfs.py
LIST=${LIST:-$M12/b.list}                 # 7z l of the system volume
USERFILE=${USERFILE:-$REPO/tests/qemu/test-user.txt}
HFSPLUS=${HFSPLUS:-/root/opt/libdmg-hfsplus/bin/hfsplus}
PICTURE=${PICTURE:-$M12/desktop.jpg}      # the desktop's picture; without the file XNU shows a plain colour
MB=${MB:-28000}
T=$M12/os265u3/System/Library/Templates/Data
make -s -C "$REPO/userland/wsnogpu"; make -s -C "$REPO/userland/pairtest"
[ -d "$BASE" ] || { echo "run FULL=1 tests/qemu/mk-u3-sd.sh first ($BASE is missing)" >&2; exit 1; }

# Hard links again: no data is copied twice. Later folders win over earlier ones.
R=$OUT/u3-stage-gui; rm -rf "$R"; cp -al "$BASE" "$R"
[ ! -d "$R/System/Volumes/Preboot" ] || rmdir "$R/System/Volumes/Preboot"      # see mk-u3-sd.sh
over() { cp -al --remove-destination "$1/." "$R/${2:-}"; }
for d in "$APPS" "$GUI" "$FONTS" "$HID"; do
	for s in System usr Library; do [ ! -d "$d/$s" ] || { mkdir -p "$R/$s"; over "$d/$s" "$s"; }; done
done
over "$ZBM/usr" usr
mkdir -p "$R"/System/Cryptexes/{OS,App}; over "$CX" System/Cryptexes/OS; over "$APPCX" System/Cryptexes/App
mkdir -p "$R/Applications"; ln -sfn ../System/Cryptexes/App/System/Applications/Safari.app "$R/Applications/Safari.app"
find "$R" -name "*:com.apple.*" -delete      # what 7z writes next to compressed files; only this copy's names
# 7z -snl puts its output directory in front of absolute link targets: undo that.
for d in "$APPS" "$GUI" "$FONTS" "$ZBM" "$HID" "$CX" "$APPCX"; do
	find "$R" -type l -lname "$d/*" -print0 | while IFS= read -r -d '' l; do t=$(readlink "$l"); ln -sfn "${t#"$d"}" "$l"; done
done
# XNU sees that a program speaks a language by its LANGUAGE.lproj folder, also when that is empty; 7z
# with a list of files leaves empty folders out. Without them the login window shows raw text keys.
grep '/\(en\|English\|Base\)\.lproj$' "$LIST" | grep 'D\.\.\.' | cut -c54- |
	grep '^\(System/Library\|System/Applications\|usr\|Library\)' | sed "s|^|$R/|" | tr '\n' '\0' | xargs -0 mkdir -p

# launchd: WindowServer and loginwindow back in; WindowServer with userland/wsnogpu (no GPU driver).
OFF=$REPO/tests/qemu/u3-services-off.txt; X=$R/System/Library/xpc/launchd.plist
O=$M12/os265u3; D=$R/System/Library/LaunchDaemons; KEEP=(--keep WindowServer --keep loginwindow)
cp -al --remove-destination "$O/System/Library/LaunchDaemons/." "$D/"
rm -f "$X"
python3 "$REPO/tools/launchd_off.py" "${KEEP[@]}" "$OFF" "$O/System/Library/xpc/launchd.plist" --files |
	while IFS= read -r f; do rm -f "$R$f"; done
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT; mkdir "$W/plists"
python3 "$REPO/tools/launchd_off.py" "${KEEP[@]}" --env WindowServer DYLD_INSERT_LIBRARIES=/usr/local/lib/wsnogpu.dylib \
	--plists "$W/plists" "$OFF" "$O/System/Library/xpc/launchd.plist" "$X"
for f in "$W"/plists/*; do install -m 644 "$f" "$D/"; done
sed 's/#.*//' "$REPO/tests/qemu/u3-agents-off.txt" | awk 'NF { print $1 }' | while read -r a; do
	rm -f "$R/System/Library/LaunchAgents/com.apple.$a.plist"
done
install -D -m 755 -t "$R/usr/local/lib" "$REPO"/userland/wsnogpu/{wsnogpu,cisw}.dylib
install -D -m 755 -t "$R/usr/local/bin" "$REPO/userland/pairtest/pairtest"      # to be run on the Pi, see docs/M13
python3 - "$R/System/Library/LaunchAgents/com.apple.iconservices.iconservicesagent.plist" <<'P'
import os, plistlib, sys
p = sys.argv[1]; d = plistlib.load(open(p, "rb")); os.remove(p)          # a new file: the old one is a hard link
d["EnvironmentVariables"] = {"DYLD_INSERT_LIBRARIES": "/usr/local/lib/cisw.dylib"}
plistlib.dump(d, open(p, "wb"))
P
# The desktop picture comes from an "extension", a program of its own. WallpaperAgent asks all that are there and gives
# up after some seconds; on a busy computer that leaves the desktop white. Only the one for a picture stays.
for e in Aerials Dynamic Gradient Legacy Macintosh Monterey Sequoia Sonoma Ventura; do
	rm -rf "$R/System/Library/ExtensionKit/Extensions/Wallpaper${e}Extension.appex"
done
rm -rf "$R/System/Library/ExtensionKit/Extensions/NeptuneOneWallpaper.appex"
# Until then it draws the system's default picture, 3840x2160 in HEVC: almost 3 minutes of processor time at the worst
# moment. A small one in its place. (A copy: the files here are hard links to the unpacked original.)
if [ -f "$PICTURE" ]; then for e in heic jpg; do
	cp --remove-destination "$PICTURE" "$R/System/Library/Wallpapers/.default/DefaultAerial.$e"
done; fi
# And it asks only once. Our job starts it anew when the rush after the login is over.
tr -d '\r' <"$REPO/userland/wallpaper-again" >"$W/again"; install -D -m 755 "$W/again" "$R/usr/local/libexec/wallpaper-again"
python3 - "$R/System/Library/LaunchAgents/darwin-rpi4.wallpaper-again.plist" <<'P'
import plistlib, sys
plistlib.dump({"Label": "darwin-rpi4.wallpaper-again", "ProgramArguments": ["/usr/local/libexec/wallpaper-again"],
               "RunAtLoad": True, "LimitLoadToSessionType": "Aqua", "ProcessType": "Background"}, open(sys.argv[1], "wb"))
P

# Settings: no Setup Assistant (it needs Metal), no transparency and motion (all drawing is done by the CPU)
mkdir -p "$R/private/var/db" "$R/Library/Preferences/SystemConfiguration"; : >"$R/private/var/db/.AppleSetupDone"
python3 - "$R/Library/Preferences" <<'P'
import plistlib, sys, os
def put(name, d):
    p = os.path.join(sys.argv[1], name)
    if os.path.lexists(p): os.remove(p)
    plistlib.dump(d, open(p, "wb"))
put(".GlobalPreferences.plist", {"CAEnableIOSurfaceCompression": False, "AppleLanguages": ["en-US"], "AppleLocale": "en_US"})
put("com.apple.universalaccess.plist", {"reduceTransparency": True, "reduceMotion": True})
# XNU 26's glass needs a GPU: with it sidebars are grey 128/128/128 and menus have no background. Without it the
# system draws its older look, for which the software compositor is enough.
os.makedirs(os.path.join(sys.argv[1], "FeatureFlags/Domain"), exist_ok=True)
put("FeatureFlags/Domain/SwiftUI.plist", {"Solarium": {"Enabled": False}})
# "Recents", what Finder shows first, waits for Spotlight for ever: the home folder instead. No screen saver.
put("com.apple.finder.plist", {"NewWindowTarget": "PfHm"})
put("com.apple.screensaver.plist", {"idleTime": 0, "loginWindowIdleTime": 0})
# The text cursor fades in and out all the time, which takes a whole core. This is a setting of Accessibility.
put("com.apple.Accessibility.plist", {"PrefersNonBlinkingCursorIndicator": True})
# no "The disk you attached was not readable ... Initialize" for the firmware's partition: our kernel has no FAT
put("SystemConfiguration/com.apple.DiskArbitration.diskarbitrationd.plist", {"DADisableUnreadableNotification": True})
P
tr -d '\r' <"$REPO/userland/rc.server" >"$W/rc.server"; install -m 755 "$W/rc.server" "$R/private/etc/rc.server"
python3 "$REPO/tools/mac_user.py" "$T" "$USERFILE" "$W/user" $([ ! -f "$PICTURE" ] || echo "$PICTURE"); cp -a --remove-destination "$W/user/." "$R/"
find "$R" | wc -l

SD=$OUT/u3-gui.img; NEW=$SD.new; rm -f "$NEW"; truncate -s $(((MB + 1) * 1048576)) "$NEW"
printf 'label: dos\nstart=2048, size=%d, type=af\n' $((MB * 2048)) | sfdisk -q "$NEW"
L=$(losetup --show -f -o 1048576 --sizelimit $((MB * 1048576)) "$NEW"); trap 'losetup -d "$L"; rm -rf "$W"' EXIT
mkfs.hfsplus -J -v U3Root "$L" >/dev/null
"$HFSPLUS" -s clone_link -m no "$L" addall "$R" / >"$OUT/gui-addall.log" 2>&1 || { tail -5 "$OUT/gui-addall.log"; exit 1; }
python3 "$REPO/tools/hfs_restrict.py" "$L" --system
python3 "$REPO/tools/hfs_restrict.py" "$L" dyld_shared_cache_arm64e
fsck.hfsplus -fn "$L" >"$OUT/gui-fsck.log" 2>&1 || true        # see mk-u3-sd.sh about the "minor repair" line
grep '^   ' "$OUT/gui-fsck.log" | grep -vE 'Executing fsck_hfs|The volume name is|Volume header needs minor repair' &&
	{ echo "the image has file system errors ($OUT/gui-fsck.log)" >&2; exit 1; }
grep -q 'Checking volume information' "$OUT/gui-fsck.log" || { echo "fsck did not finish" >&2; exit 1; }
sync "$NEW"; chmod a+rw "$NEW"; mv "$NEW" "$SD"; ls -las "$SD"
