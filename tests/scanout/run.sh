#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Builds and runs scanout_test.cpp on a PC with a C++ compiler; no kernel, no Pi. A few seconds.
# With an argument the GPU does not wait for the display: the test has to fail then.
set -euo pipefail
cd "$(dirname "$0")/../.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
for h in $(grep -hoE '^#include <[^>]+>' xnu/graphics/PIEMacScanout.cpp xnu/graphics/PIEMacSurface.h | tr -d '<>' | cut -d' ' -f2); do
	mkdir -p "$t/kernel/$(dirname "$h")"
	: > "$t/kernel/$h"              # everything needed from them is in stubs.h
done
${CXX:-c++} -std=c++20 -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wno-unknown-pragmas -Wno-address-of-packed-member \
	-include tests/scanout/stubs.h -I"$t/kernel" -Ixnu/graphics -o "$t/scanout_test" tests/scanout/scanout_test.cpp
ASAN_OPTIONS=detect_leaks=0 "$t/scanout_test" "$@"    # the stubs give nothing back
