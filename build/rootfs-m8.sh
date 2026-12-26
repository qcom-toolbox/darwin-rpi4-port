#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M8: HFS+ RAM-disk root with dyld, the libSystem closure of the programs on it, our static
# PID 1 (userland/m8-init), /bin/hello (userland/hello) and /bin/sh (userland/sh), bundled with the BCM2711 kernel.
#
#   wsl -d Ubuntu-26.04 -u root -- bash build/rootfs-m8.sh
#
# Every library comes from pietoolchain's pkgroot. Provenance check: a file whose pkgroot
# project is one of pietoolchain's prebuilt ports (userland/*/debs, downloaded binaries)
# is refused. See docs/M8-plan.md and the ADR 0002 correction.
# Output: out/m8-root.hfs, out/m8.bundle, out/m8-root.manifest
#
# M9 (disk root): ROOT_ON=disk builds the same root as a file system image (IMG, SIZE, LABEL)
# for a partition of MBR type 0xAF, and a bundle WITHOUT a RAM disk: the kernel then mounts
# the first IOMedia with Content Apple_HFS (MBR 0xAF maps to it in KernelConfigTables).
set -euo pipefail

REPO=$(cd "$(dirname "$0")/.." && pwd)
TC=/usr/lib/pietoolchain/toolchain
OTOOL=$TC/prefix/bin/aarch64-apple-darwin-otool
PT=${PIETOOLCHAIN_SRC:-/root/build/darwin-toolchain/pietoolchain}
PKGROOT=$PT/debian/build/build/pkgroot
HFSPLUS=${HFSPLUS:-/root/opt/libdmg-hfsplus/bin/hfsplus}
KERNEL=$REPO/out/xnu/kernel.development.bcm2711
ROOT_ON=${ROOT_ON:-ramdisk}          # ramdisk (M8) or disk (M9)
IMG=${IMG:-$REPO/out/m8-root.hfs}
BUNDLE=${BUNDLE:-$REPO/out/m8.bundle}
MANIFEST=${MANIFEST:-$REPO/out/m8-root.manifest}
LABEL=${LABEL:-M8Root}
if [ "$ROOT_ON" = disk ]; then
	BOOTARGS=${BOOTARGS:-"debug=0x8 serial=3 -v"}
else
	BOOTARGS=${BOOTARGS:-"rd=md0 debug=0x8 serial=3 -v"}
fi
SIZE=${SIZE:-160M}    # G4: Weston, fonts and keymaps (was 48M)
# PID 1: pie (G1, default) = Blueberry Pie's init 8 (a bootstrap server, launchd jobs; built
# from source by build/ports.sh init=8, unpacked by build/ports-root.sh) with our /etc/rc,
# /etc/profile and the local.update job; m8 = our static userland/m8-init (fallback).
INIT=${INIT:-pie}

[ -f "$KERNEL" ] || { echo "no $KERNEL (run build/xnu-bcm2711.sh)" >&2; exit 1; }
[ -d "$PKGROOT" ] || { echo "no $PKGROOT (run build/darwin-toolchain.sh sdk)" >&2; exit 1; }

# Projects that pietoolchain installs from downloaded .debs rather than building.
PORTS=$(cd "$PT/userland" && ls -d */debs | sed 's|/debs||' | tr '\n' ' ')

make -s -C "$REPO/userland/m8-init"
make -s -C "$REPO/userland/sync"
make -s -C "$REPO/userland/hello"
make -s -C "$REPO/userland/sh"
make -s -C "$REPO/userland/smptest"
make -s -C "$REPO/userland/gpuqueue"
make -s -C "$REPO/userland/kextload"
make -s -C "$REPO/userland/net"
make -s -C "$REPO/userland/dhcpc"
NET_ROOT=$REPO/userland/net/obj/root
KEXTS=$REPO/out/kexts
[ -d "$KEXTS/PIEEthernet.kext" ] || { echo "no $KEXTS (run KEXTS=1 build/xnu-bcm2711.sh)" >&2; exit 1; }
make -s -C "$REPO/userland/tools"
TOOLS_ROOT=$REPO/userland/tools/obj/root

# install_name -> file. Port libraries come from out/ports-root (our from-source builds,
# build/ports.sh; M8d); anything else from pietoolchain's pkgroot, refusing its prebuilt ports.
PORTS_ROOT=${PORTS_ROOT:-$REPO/out/ports-root}
declare -A FILE_OF
resolve() {
	local name=$1 hit proj
	if [ -e "$PORTS_ROOT$name" ]; then
		FILE_OF[$name]=$PORTS_ROOT$name
		echo "$name <- out/ports-root (built from source, build/ports.sh)" >>"$MANIFEST"
		return
	fi
	hit=$(find "$PKGROOT" -path "*$name" -not -type d -print -quit)
	[ -n "$hit" ] || { echo "rootfs-m8: $name not found in pkgroot" >&2; exit 1; }
	proj=${hit#"$PKGROOT"/}; proj=${proj%%/*}
	case " $PORTS " in *" $proj "*) echo "rootfs-m8: $name comes from prebuilt port $proj: refused" >&2; exit 1 ;; esac
	FILE_OF[$name]=$hit
	echo "$name <- pkgroot/$proj" >>"$MANIFEST"
}

# The dylib closure of a Mach-O, by install name (absolute paths only).
closure() {
	local todo=("$@") seen=" " f d
	while [ ${#todo[@]} -gt 0 ]; do
		f=${todo[0]}; todo=("${todo[@]:1}")
		for d in $("$OTOOL" -L "$f" | tail -n +2 | awk '{print $1}'); do
			case "$d" in /*) ;; *) echo "rootfs-m8: non-absolute dependency $d of $f" >&2; exit 1 ;; esac
			case "$seen" in *" $d "*) continue ;; esac
			seen="$seen$d "
			[ -n "${FILE_OF[$d]:-}" ] || resolve "$d"
			todo+=("${FILE_OF[$d]}")
		done
	done
}

mkdir -p "$REPO/out"
: >"$MANIFEST"
PORTS_ROOT=${PORTS_ROOT:-$REPO/out/ports-root}
if [ "$INIT" = pie ]; then
	[ -x "$PORTS_ROOT/sbin/launchd" ] || { echo "no $PORTS_ROOT/sbin/launchd (build/ports.sh init=8; build/ports-root.sh)" >&2; exit 1; }
	INIT_BIN=$PORTS_ROOT/sbin/launchd
	echo "/sbin/launchd <- out/ports-root (blueberrypieos/init 8, built from source)" >>"$MANIFEST"
	echo "/bin/launchctl <- out/ports-root (blueberrypieos/init 8, built from source)" >>"$MANIFEST"
	for f in /etc/rc /etc/rc.shutdown /etc/profile /System/Library/LaunchDaemons/local.update.plist; do echo "$f <- userland/root" >>"$MANIFEST"; done
	echo "/bin/sync <- userland/sync (system_cmds @5617d9cb)" >>"$MANIFEST"
else
	INIT_BIN=$REPO/userland/m8-init/launchd
	echo "/sbin/launchd <- userland/m8-init" >>"$MANIFEST"
fi
echo "/bin/hello <- userland/hello" >>"$MANIFEST"
echo "/bin/sh <- userland/sh (shell_cmds @1a96a6fa, NO_HISTORY)" >>"$MANIFEST"
echo "/bin/smptest <- userland/smptest" >>"$MANIFEST"
echo "/bin/gpuqueue <- userland/gpuqueue" >>"$MANIFEST"
echo "/sbin/kextload <- userland/kextload" >>"$MANIFEST"
for t in ifconfig ping route; do echo "/sbin/$t <- userland/net (network_cmds @22e2d044)" >>"$MANIFEST"; done
echo "/etc/net-up <- userland/root" >>"$MANIFEST"
echo "/sbin/dhcpc <- userland/dhcpc (blueberrypieos/dhcpc @0818ded0)" >>"$MANIFEST"
for k in System IONetworkingFamily PIEEthernet; do echo "/System/Library/Extensions/$k.kext <- out/kexts (build/xnu-bcm2711.sh KEXTS=1)" >>"$MANIFEST"; done
# M11 G2 (when built): IOSurface.kext, PIEGfx.kext and piegfxctl from out/g2 (pieosurface 2 and
# piegfx 3 from source against our kernel; build/g2.sh), and /etc/gfx-up.
G2=$REPO/out/g2
G2_KEXTS=() G2_PROGS=()
if [ -d "$G2/PIEGfx.kext" ]; then
	G2_KEXTS=(IOSurface PIEGfx) G2_PROGS=("$G2/piegfxctl")
	echo "/System/Library/Extensions/IOSurface.kext <- out/g2 (blueberrypieos/pieosurface 2, from source)" >>"$MANIFEST"
	echo "/System/Library/Extensions/PIEGfx.kext <- out/g2 (blueberrypieos/piegfx 3, from source)" >>"$MANIFEST"
	echo "/usr/sbin/piegfxctl <- out/g2 (blueberrypieos/piegfx 3, from source)" >>"$MANIFEST"
	echo "/etc/gfx-up <- userland/root" >>"$MANIFEST"
fi
# ioreg (Apple IOKitTools-125 via blueberrypieos/iokittools 125+ds1-1, built from source by
# build/ports.sh; its packaging step fails at pie-cdhash, so the built binary is taken):
# shows the kernel's device tree and I/O Registry.
# G3 (when built): IOSurface.framework, pie-gpud and its tests, piegpu-core and the vc4 driver,
# from out/ports (build/ports.sh CROSS=1 ...), unpacked whole (symlinks left out: the binaries
# use the frameworks' Versions/A paths).
G3_DEBS=(pieosurfaceframework_2 piedisplay_2 piedisplay-tests_2 piegpu-core_2 piegpu-vc4_2)
G3_TREE=$(mktemp -d)
G3_FILES=()
if [ -f "$REPO/out/ports/piegpu-vc4_2_darwin-arm64.deb" ]; then
	for d in "${G3_DEBS[@]}"; do
		dpkg-deb -x "$REPO/out/ports/${d}_darwin-arm64.deb" "$G3_TREE"
		echo "${d} <- out/ports (built from source, build/ports.sh CROSS=1)" >>"$MANIFEST"
	done
	# G4 (when built, build/g4.sh): Weston 16 and its run-time closure, all from source.
	if [ -f "$REPO/out/ports/weston_16.0.1+ds1-3_darwin-arm64.deb" ]; then
		for n in libffi libwayland libxkbcommon xkeyboard-config libpixman libudev libevdev libmtdev \
		         libepoll-shim libinput libseat seatd libdisplay-info libpng libfreetype libexpat \
		         fontconfig fonts-dejavu libcairo libvulkan libweston-16-0 weston pie-session; do
			d=$(ls "$REPO"/out/ports/"${n}"_*_darwin-arm64.deb 2>/dev/null | head -1)
			[ -n "$d" ] || { echo "rootfs-m8: G4 package $n not built" >&2; exit 1; }
			dpkg-deb -x "$d" "$G3_TREE"
			echo "$(basename "$d" .deb) <- out/ports (built from source, build/g4.sh)" >>"$MANIFEST"
		done
	fi
	# docs and manuals stay off; data that Weston, fontconfig and xkbcommon read stays.
	rm -rf "$G3_TREE/usr/share/doc" "$G3_TREE/usr/share/man" "$G3_TREE/usr/share/info"
	mapfile -t G3_FILES < <(find "$G3_TREE" -type f | sort)
	echo "/etc/passwd /etc/master.passwd /etc/group <- userland/root" >>"$MANIFEST"
	for f in "${G3_FILES[@]}"; do
		file -b "$f" | grep -q Mach-O && G2_PROGS+=("$f")
	done
fi
if [ -f "$G2/ioreg" ]; then
	G2_PROGS+=("$G2/ioreg")
	echo "/usr/sbin/ioreg <- out/g2 (blueberrypieos/iokittools 125+ds1-1 @dd1343b1, from source)" >>"$MANIFEST"
fi
resolve /usr/lib/dyld
mapfile -t TOOL_FILES < <(cd "$TOOLS_ROOT" && find . -type f | sed 's|^\.||' | sort)
for t in "${TOOL_FILES[@]}"; do echo "$t <- userland/tools" >>"$MANIFEST"; done
echo "/etc/motd <- userland/root" >>"$MANIFEST"
for f in "${G3_FILES[@]}"; do FILE_OF[${f#"$G3_TREE"}]=$f; done
INIT_PROGS=()
[ "$INIT" = pie ] && INIT_PROGS=("$PORTS_ROOT/sbin/launchd" "$PORTS_ROOT/bin/launchctl" "$REPO/userland/sync/sync")
closure "${INIT_PROGS[@]}" "${G2_PROGS[@]}" "$REPO/userland/hello/hello" "$REPO/userland/sh/sh" "$REPO/userland/smptest/smptest" "$REPO/userland/gpuqueue/gpuqueue" "$REPO/userland/kextload/kextload" "$NET_ROOT"/sbin/* "$REPO/userland/dhcpc/obj/dhcpc" "${TOOL_FILES[@]/#/$TOOLS_ROOT}"

rm -f "$IMG"
truncate -s "$SIZE" "$IMG"
mkfs.hfsplus -v "$LABEL" "$IMG" >/dev/null
for d in /bin /sbin /dev /tmp /etc /usr /usr/bin /usr/lib /usr/lib/system /System /System/Library /System/Library/Extensions /var /var/run /var/run/dhcpc /var/db /var/root /System/Library/LaunchDaemons /usr/sbin /var/log /var/empty; do
	"$HFSPLUS" "$IMG" mkdir "$d"
done
add() { "$HFSPLUS" "$IMG" add "$1" "$2"; "$HFSPLUS" "$IMG" chmod "$3" "$2"; }
# hfsplus add does not create parent directories (frameworks live in deep ones: G2).
declare -A MADE
mkdirs() {
	local d=$1 parts="" p
	IFS=/ read -ra P <<<"${d#/}"
	for p in "${P[@]}"; do
		parts="$parts/$p"
		[ -n "${MADE[$parts]:-}" ] || { "$HFSPLUS" "$IMG" mkdir "$parts" >/dev/null 2>&1 || true; MADE[$parts]=1; }
	done
}
add "$INIT_BIN" /sbin/launchd 755
if [ "$INIT" = pie ]; then
	add "$PORTS_ROOT/bin/launchctl" /bin/launchctl 755
	add "$REPO/userland/sync/sync" /bin/sync 755
	add "$REPO/userland/root/etc/rc" /etc/rc 644
	add "$REPO/userland/root/etc/rc.shutdown" /etc/rc.shutdown 644
	add "$REPO/userland/root/etc/profile" /etc/profile 644
	for f in passwd master.passwd group; do add "$REPO/userland/root/etc/$f" /etc/$f 644; done
	add "$REPO/userland/root/System/Library/LaunchDaemons/local.update.plist" /System/Library/LaunchDaemons/local.update.plist 644
fi
add "$REPO/userland/hello/hello" /bin/hello 755
add "$REPO/userland/sh/sh" /bin/sh 755
add "$REPO/userland/smptest/smptest" /bin/smptest 755
add "$REPO/userland/gpuqueue/gpuqueue" /bin/gpuqueue 755
add "$REPO/userland/kextload/kextload" /sbin/kextload 755
for t in ifconfig ping route; do add "$NET_ROOT/sbin/$t" "/sbin/$t" 755; done
add "$REPO/userland/root/etc/net-up" /etc/net-up 755
add "$REPO/userland/dhcpc/obj/dhcpc" /sbin/dhcpc 755
for k in System IONetworkingFamily PIEEthernet; do
	"$HFSPLUS" "$IMG" mkdir "/System/Library/Extensions/$k.kext"   # addall needs the target to exist
	"$HFSPLUS" "$IMG" addall "$KEXTS/$k.kext" "/System/Library/Extensions/$k.kext" >/dev/null
done
for k in "${G2_KEXTS[@]}"; do
	"$HFSPLUS" "$IMG" mkdir "/System/Library/Extensions/$k.kext"
	"$HFSPLUS" "$IMG" addall "$G2/$k.kext" "/System/Library/Extensions/$k.kext" >/dev/null
done
if [ ${#G2_KEXTS[@]} -gt 0 ]; then
	add "$G2/piegfxctl" /usr/sbin/piegfxctl 755
	add "$REPO/userland/root/etc/gfx-up" /etc/gfx-up 755
	add "$REPO/userland/root/etc/weston-up" /etc/weston-up 755
fi
[ -f "$G2/ioreg" ] && add "$G2/ioreg" /usr/sbin/ioreg 755
# M12 U1: our own static arm64e test program (PAC + LSE), when built (userland/a64etest).
[ -f "$REPO/userland/a64etest/a64etest" ] && add "$REPO/userland/a64etest/a64etest" /bin/a64etest 755
[ -f "$REPO/userland/u1btest/u1btest" ] && add "$REPO/userland/u1btest/u1btest" /bin/u1btest 755
[ -f "$REPO/userland/pairtest/pairtest" ] && add "$REPO/userland/pairtest/pairtest" /bin/pairtest 755
for f in s-nopie s-pie s-fault s-spmis u1bprog; do [ -f "$REPO/userland/hwdiag/$f" ] && add "$REPO/userland/hwdiag/$f" /bin/$f 755; done   # M12 U1 hardware diagnosis
[ -f "$REPO/userland/u1btest/u1btest-dump" ] && add "$REPO/userland/u1btest/u1btest-dump" /bin/u1bdump 755   # DUMP=t_name build, for diagnosis
# G3: whole packages from our from-source builds; the pie-gpud job file goes to /etc/gpud.
declare -A ADDED
for f in "${G3_FILES[@]}"; do
	dst=${f#"$G3_TREE"}
	case "$dst" in /System/Library/LaunchDaemons/com.blueberrypieos.system.gpud.plist) dst=/etc/gpud/${dst##*/} ;; esac
	# Packages use XNU's layout (/etc -> /private/etc); our root has real /etc and /var.
	case "$dst" in /private/etc/*|/private/var/*) dst=${dst#/private} ;; esac
	mkdirs "$(dirname "$dst")"
	mode=644; [ -x "$f" ] && mode=755
	add "$f" "$dst" $mode
	ADDED[$dst]=1 ADDED[${f#"$G3_TREE"}]=1    # also its package path: not added a second time there
done
# G4: the packages' symlinks, as links (hfsplus has no symlink command; addall clones links
# with -s clone_link). xkbcommon finds its data only through /usr/share/X11/xkb, a link to
# ../xkeyboard-config-2; Weston on the Pi said "failed to compile global XKB keymap" without it.
if [ -n "${G3_TREE:-}" ]; then
	while IFS= read -r l; do
		dst=${l#"$G3_TREE"}
		case "$dst" in /private/etc/*|/private/var/*) dst=${dst#/private} ;; esac
		[ -z "${ADDED[$dst]:-}" ] || continue
		t=$(mktemp -d); ln -s "$(readlink "$l")" "$t/${dst##*/}"
		mkdirs "$(dirname "$dst")"
		"$HFSPLUS" -s clone_link "$IMG" addall "$t" "$(dirname "$dst")" >/dev/null 2>&1 \
			|| { echo "rootfs-m8: could not add link $dst" >&2; exit 1; }
		rm -rf "$t"; ADDED[$dst]=1
		echo "$dst -> $(readlink "$l") <- out/ports (package link)" >>"$MANIFEST"
	done < <(find "$G3_TREE" -type l | sort)
fi
"$HFSPLUS" "$IMG" ls /System/Library/Extensions
for t in "${TOOL_FILES[@]}"; do add "$TOOLS_ROOT$t" "$t" 755; done
add "$REPO/userland/root/etc/motd" /etc/motd 644
for name in "${!FILE_OF[@]}"; do
	[ -z "${ADDED[$name]:-}" ] || continue
	mkdirs "$(dirname "$name")"
	add "${FILE_OF[$name]}" "$name" 755
done
"$HFSPLUS" "$IMG" ls /usr/lib/system | tail -n +2 | wc -l | sed 's/^/files in \/usr\/lib\/system: /'

if [ "$ROOT_ON" = disk ]; then
	python3 "$REPO/bootloader/american-pie/mkbundle.py" -o "$BUNDLE" -k "$KERNEL" -a "$BOOTARGS"
else
	python3 "$REPO/bootloader/american-pie/mkbundle.py" -o "$BUNDLE" -k "$KERNEL" -r "$IMG" -a "$BOOTARGS"
fi
sort -o "$MANIFEST" "$MANIFEST"
wc -l <"$MANIFEST" | sed 's/^/manifest entries: /'
sha256sum "$IMG" "$BUNDLE"
