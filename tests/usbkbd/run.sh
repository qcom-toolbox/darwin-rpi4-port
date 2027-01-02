#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Builds and runs test.c on a PC; a second. run.sh [USBKBD.C]: another version of the driver (that of 0.0.3 has to fail).
set -euo pipefail
source=$(realpath "${1:-$(dirname "$0")/../../bootloader/american-pie/usbkbd.c}")
cd "$(dirname "$0")"
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
# The driver as it is, but its two ways to the registers go to the model.
tr -d '\r' < "$source" | sed 's/^r32(uint64_t pa)$/__attribute__((unused)) raw_r32(uint64_t pa)/; s/^w32(uint64_t pa, uint32_t v)$/__attribute__((unused)) raw_w32(uint64_t pa, uint32_t v)/' > "$t/usbkbd.c"
for h in lib fdt mbox; do echo '#include "model.h"' > "$t/$h.h"; done
cp ../../bootloader/american-pie/usbkbd.h model.h "$t/"
# The bridge reaches memory below 3 GB only: no position-independent program.
${CC:-cc} -std=gnu11 -g -O1 -no-pie -fno-pie -Wall -Wno-unused-function -Wno-pointer-to-int-cast -I"$t" -o "$t/test" test.c
"$t/test"
