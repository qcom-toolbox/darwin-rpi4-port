#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M11 G4: build Weston and its darwin-arm64 dependency closure from source, in dependency order
# (computed from the repos' debian/control Build-Depends, :native build tools left out), each
# against the cross-root of everything built before it (build/cross-root.sh; CROSS=1 ports.sh).
#   wsl -d Ubuntu-26.04 -u root -- bash build/g4.sh [FIRST_PORT]     (FIRST_PORT: resume there)
# Output: out/ports/*.deb
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
PORTS=(
	libffi=3.8.3+ds1-1
	wayland=1.26.0+ds1-1
	wayland-protocols=1.49+ds1-1
	pie-wayland-protocols=4
	libxkbcommon=1.13.2+ds1-1
	pixman=0.46.4+ds1-1
	libudev=2
	libevdev=1.14.0+ds1-1
	mtdev=1.1.7+ds1-1
	epoll-shim=0.0.20240608+ds1-1
	libinput=1.32.0+ds1-1
	seatd=0.9.3+ds2-1
	libdisplay-info=0.4.0+ds1-1
	libpng=1.6.59+ds1-1
	freetype=2.14.3+ds1-1
	libexpat=2.11.0+ds1-1
	fontconfig=2.17.1+ds1-2
	cairo=1.18.6+ds1-1
	vulkan-headers=1.4.363.0+ds1-1
	vulkan-loader=1.4.363.0+ds1-1
	weston=16.0.1+ds1-3
	# run-time only (weston Depends)
	xkeyboard-config=2.48+ds1-1
	fonts-dejavu=2.37+ds1-2
)
started=${1:-}
for p in "${PORTS[@]}"; do
	name=${p%%=*}
	if [ -n "$started" ] && [ "$name" != "$started" ]; then continue; fi
	started=""
	bash "$REPO/build/cross-root.sh" >/dev/null
	log=/root/build/ports/g4-$name.out
	if CROSS=1 bash "$REPO/build/ports.sh" "$p" >"$log" 2>&1; then
		grep -E '^===|built|IDENTICAL|differs' "$log"
	else
		tail -20 "$log"; echo "g4: stopped at $name (resume: build/g4.sh $name)" >&2; exit 1
	fi
done
echo "g4: all built"
