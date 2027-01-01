#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# The kernel's crypto loops against a processor that has the instructions: run.sh [PROGRAMS] [SEED]
# Needs aarch64-linux-gnu-gcc and qemu-aarch64 (or runs on such a computer).
set -e
cd "$(dirname "$0")"
out=$(mktemp -d)
trap 'rm -r "$out"' EXIT
aarch64-linux-gnu-gcc -O2 -static -march=armv8-a+crypto -Wall -Wno-unused-function -Wno-unused-variable -Ishim -include shim.h \
	-o "$out/test" test.c ../../xnu/a72/a72_run.c ../../xnu/a72/a72_ext.c
qemu-aarch64 -cpu max "$out/test" "$@"
