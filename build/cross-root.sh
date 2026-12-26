#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# G3: the cross-root that pietoolchain's package builds read their darwin-arm64 build
# dependencies from (rules.mk: PIE_CROSS_ROOT, normally filled by pie-cross-deps with packages
# DOWNLOADED from Blueberry Pie's repository). Ours holds only what we built from source:
#   - /root/build/g2/devroot: our kernel-dev root (build/kernel-dev.sh) plus IOSurface's and
#     PIEGfx's installed headers and kexts (build/g2.sh);
#   - every package in out/ports (build/ports.sh), unpacked.
#   wsl -d Ubuntu-26.04 -u root -- bash build/cross-root.sh
# Output: /root/build/cross-root (build/ports.sh uses it with CROSS=1).
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
X=${CROSS_ROOT:-/root/build/cross-root}
DEV=${G2_WORK:-/root/build/g2}/devroot
[ -d "$DEV/usr/include/PIEGfx" ] || { echo "no $DEV/usr/include/PIEGfx (run build/g2.sh)" >&2; exit 1; }
rm -rf "$X" && mkdir -p "$X"
cp -a "$DEV/." "$X/"
for d in "$REPO"/out/ports/*.deb; do dpkg-deb -x "$d" "$X"; done
echo "cross-root: $(find "$X" -type f | wc -l) files from $(ls "$REPO"/out/ports/*.deb | wc -l) packages plus the dev root"
