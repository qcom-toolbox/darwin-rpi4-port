#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M8d: build Blueberry Pie's darwin-arm64 ports from source, at the exact versions whose
# prebuilt .debs pietoolchain downloads (its userland/<port>/debs), and compare the results
# with those downloads.
#
#   wsl -d Ubuntu-26.04 -u root -- bash build/ports.sh PORT...      e.g. libutil ncurses
#   ... build/ports.sh PORT=VERSION ...   a package that pietoolchain does not pin (G1 on):
#                                         tag blueberry-pie-os/VERSION, every Package in
#                                         debian/control, no download to compare with
#
# For each port: clone github.com/blueberrypieos/PORT at tag blueberry-pie-os/VERSION, apply
# its debian/patches series, `dpkg-buildpackage -a darwin-arm64 -b -us -uc -d`, and put the
# .debs in out/ports/. Then unpack ours and the downloaded ones and compare every file's
# SHA-256 (reproducible builds should match).
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
PT=${PIETOOLCHAIN_SRC:-/root/build/darwin-toolchain/pietoolchain}
WORK=${WORK:-/root/build/ports}
OUT=$REPO/out/ports
DL=${DL:-$PT/debian/build}          # where pietoolchain's build left the downloaded .debs
mkdir -p "$WORK" "$OUT"

[ "$(id -u)" = 0 ] || { echo "run as root (wsl -u root)" >&2; exit 1; }
dpkg --print-foreign-architectures | grep -qx darwin-arm64 || dpkg --add-architecture darwin-arm64
command -v quilt >/dev/null || DEBIAN_FRONTEND=noninteractive apt-get install -y -q quilt >/dev/null

for arg in "$@"; do
	port=${arg%%=*}
	debs=$PT/userland/$port/debs
	if [ "$arg" != "$port" ]; then
		ver=${arg#*=}; debs=""
	else
		[ -f "$debs" ] || { echo "$port: no $debs (not pinned by pietoolchain: give PORT=VERSION)" >&2; exit 1; }
		ver=$(awk '{print $1}' "$debs" | sed 's|.*/||' | head -1 | sed -E 's/^[^_]+_([^_]+)_.*/\1/')
	fi
	tag="blueberry-pie-os/$ver"
	src=$WORK/$port
	repo=$port
	case $port in libipsec) repo=ipsec ;; esac    # the package name differs from its repo
	echo "=== $port $ver ($tag)"
	if [ ! -d "$src/.git" ]; then
		git clone -q --branch "$tag" "https://github.com/blueberrypieos/$repo" "$src"
	fi
	git -C "$src" checkout -q "$tag"
	git -C "$src" submodule update -q --init --recursive 2>/dev/null || true
	if [ -f "$src/debian/patches/series" ] && [ ! -d "$src/.pc" ]; then
		(cd "$src" && QUILT_PATCHES=debian/patches quilt push -a -q >/dev/null)
	fi
	if [ -n "$debs" ]; then
		names=$(awk '{print $1}' "$debs" | sed 's|.*/||')
	else
		names=$(awk '/^Package:/{print $2"_'"$ver"'_darwin-arm64.deb"}' "$src/debian/control")
	fi
	for n in $names; do rm -f "$WORK/$n"; done
	# PIE_FULL_SOURCE=1: build from the git checkout (pie-source-guard otherwise wants the .dsc).
	# CROSS=1: build against build/cross-root.sh's cross-root (our from-source -dev files only).
	cross=(); [ "${CROSS:-0}" = 1 ] && cross=(PIE_CROSS_ROOT="${CROSS_ROOT:-/root/build/cross-root}")
	(cd "$src" && env "${cross[@]}" PIE_FULL_SOURCE=1 dpkg-buildpackage -a darwin-arm64 -b -us -uc -d >"$WORK/$port.build.log" 2>&1) \
		|| { echo "$port: build FAILED, see $WORK/$port.build.log"; tail -15 "$WORK/$port.build.log"; exit 1; }

	# The packages this build made, by the names pietoolchain pins (or debian/control names).
	for line in $names; do
		ours=$WORK/$line
		[ -f "$ours" ] || { echo "$port: build made no $line" >&2; ls "$WORK"/*.deb >&2; exit 1; }
		cp "$ours" "$OUT/"
		theirs=$(find "$DL" -name "$line" -print -quit)
		if [ -z "$theirs" ]; then echo "  $line: built (no downloaded copy to compare)"; continue; fi
		rm -rf /tmp/cmp-a /tmp/cmp-b && mkdir -p /tmp/cmp-a /tmp/cmp-b
		dpkg-deb -x "$ours" /tmp/cmp-a; dpkg-deb -x "$theirs" /tmp/cmp-b
		diffs=$(diff <(cd /tmp/cmp-a && find . -type f -exec sha256sum {} + | sort -k2) \
		             <(cd /tmp/cmp-b && find . -type f -exec sha256sum {} + | sort -k2) | grep -c '^[<>]' || true)
		files=$(cd /tmp/cmp-a && find . -type f | wc -l)
		if [ "$diffs" = 0 ]; then echo "  $line: IDENTICAL to the download ($files files)"
		else echo "  $line: differs from the download ($diffs differing lines over $files files)"; fi
	done
done
