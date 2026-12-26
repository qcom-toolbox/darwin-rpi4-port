#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Share /root/build/u2 with the other WSL distros at /mnt/wsl/u2 for N seconds. The mount goes away
# when this distro stops, which WSL does soon after its last process ends: hence the loop. Now and then it also
# goes away by itself (seen on 2026-12-25, cause unknown), so it is looked after.
set -euo pipefail
mkdir -p /mnt/wsl/u2
end=$((SECONDS + ${1:-120}))
while [ $SECONDS -lt $end ]; do
	mountpoint -q /mnt/wsl/u2 || mount --bind "${OUT:-/root/build/u2}" /mnt/wsl/u2
	sleep 3
done
