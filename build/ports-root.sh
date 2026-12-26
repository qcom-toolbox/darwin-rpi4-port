#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M8d: unpack our from-source port packages (out/ports/*.deb, made by build/ports.sh) into
# out/ports-root: the headers and libraries the tools link against, and the dylibs that go on
# the Pi's root. Nothing here comes from the SDK's downloaded copies.
#   wsl -d Ubuntu-26.04 -u root -- bash build/ports-root.sh
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
OUT=$REPO/out/ports-root
rm -rf "$OUT" && mkdir -p "$OUT"
for d in "$REPO"/out/ports/*.deb; do
	dpkg-deb -x "$d" "$OUT"
	echo "unpacked $(basename "$d")"
done
find "$OUT/usr/lib" -maxdepth 1 \( -name '*.dylib' -o -name '*.a' \) | sort
