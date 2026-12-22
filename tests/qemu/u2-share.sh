#!/usr/bin/env bash
# Share /root/build/u2 with the other WSL distros at /mnt/wsl/u2 for N seconds. The mount goes away
# when this distro stops, which WSL does soon after its last process ends: hence the sleep.
set -euo pipefail
mkdir -p /mnt/wsl/u2
mountpoint -q /mnt/wsl/u2 || mount --bind "${OUT:-/root/build/u2}" /mnt/wsl/u2
sleep "${1:-120}"
