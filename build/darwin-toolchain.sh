#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Build the Darwin cross toolchain for XNU (M4+) from source, in the dedicated
# WSL distro Ubuntu-26.04 (clang-21 is the distro compiler there).
#
#   wsl -d Ubuntu-26.04 -u root -- bash build/darwin-toolchain.sh [host|sdk|all]
#
# Uses Blueberry Pie OS's toolchain sources (BSD-2-Clause), pinned by tag and commit:
#   pietoolchain-host: compiler wrappers for clang-21, cctools-port (ld64, as, ar, otool…),
#                      mig (bootstrap_cmds), xnu-make (runs xnu's makefiles on Linux)
#   pietoolchain:      the darwin-arm64 SDK (headers, AvailabilityVersions, xnu headers);
#                      only its architecture-independent SDK package is built here (-A)
# Both are built from source with dpkg-buildpackage and installed as local .debs.
# The SDK build downloads 43 prebuilt ports of Blueberry Pie, checked by SHA-256 (docs/adr/0002, Correction).
set -euo pipefail

HOST_TAG=0.3.4
HOST_COMMIT=52e78d2b60b7aba7dfca9d0e3210be5e1dcd5201
SDK_TAG=0.3.6
SDK_COMMIT=80a649f07145a00ec225f0dd77a007a459111389
WORK=${WORK:-/root/build/darwin-toolchain}
what=${1:-all}

[ "$(id -u)" = 0 ] || { echo "run as root (wsl -u root)" >&2; exit 1; }
. /etc/os-release
[ "$VERSION_ID" = "26.04" ] || { echo "expects Ubuntu 26.04, found $VERSION_ID" >&2; exit 1; }

export DEBIAN_FRONTEND=noninteractive
apt-get update -q
apt-get install -y -q git dpkg-dev build-essential devscripts equivs ca-certificates

fetch() { # repo tag commit dir
	if [ ! -d "$4/.git" ]; then
		git clone -q --branch "$2" "https://github.com/blueberrypieos/$1" "$4"
	fi
	git -C "$4" checkout -q "$3"
	test "$(git -C "$4" rev-parse HEAD)" = "$3" || { echo "$1: unexpected commit" >&2; exit 1; }
	git -C "$4" submodule update -q --init --recursive
}

build_deps() { # dir
	(cd "$1" && mk-build-deps -i -r -t 'apt-get -y -q --no-install-recommends' debian/control)
	rm -f "$1"/*-build-deps_*
}

mkdir -p "$WORK"

if [ "$what" = host ] || [ "$what" = all ]; then
	fetch pietoolchain-host "$HOST_TAG" "$HOST_COMMIT" "$WORK/pietoolchain-host"
	build_deps "$WORK/pietoolchain-host"
	(cd "$WORK/pietoolchain-host" && PIE_FULL_SOURCE=1 dpkg-buildpackage -b -us -uc -j"$(nproc)")
	apt-get install -y -q "$WORK"/pietoolchain-host_"$HOST_TAG"*_*.deb
fi

if [ "$what" = sdk ] || [ "$what" = all ]; then
	fetch pietoolchain "$SDK_TAG" "$SDK_COMMIT" "$WORK/pietoolchain"
	build_deps "$WORK/pietoolchain"
	(cd "$WORK/pietoolchain" && PIE_FULL_SOURCE=1 dpkg-buildpackage -A -us -uc -j"$(nproc)")
	apt-get install -y -q "$WORK"/pietoolchain-sdk_"$SDK_TAG"*_all.deb
fi

ls /usr/lib/pietoolchain/toolchain/prefix/bin | head -50
