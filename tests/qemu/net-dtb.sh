#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# A device tree for our QEMU's network slot (build/qemu.sh, net_slot): net-dtb.sh IN.dtb OUT.dtb
# The card itself: QEMU_ARGS="-netdev user,id=n0,hostfwd=tcp:127.0.0.1:2222-:22 -device virtio-net-device,netdev=n0"
# On the chip's own Ethernet controller (GENET, which QEMU lacks) only the driver class differs; the rest is the same.
set -euo pipefail
cp "$1" "$2"
N=/scb/virtio@7d590000
fdtput -c "$2" "$N"
fdtput -t s "$2" "$N" compatible virtio,mmio
fdtput -t x "$2" "$N" reg 0 7d590000 0 200
fdtput -t x "$2" "$N" interrupts 0 a0 1
fdtput -t s "$2" "$N" status okay
