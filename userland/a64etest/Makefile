# SPDX-License-Identifier: BSD-2-Clause
# M12 U1: our own static arm64e test program (PAC + LSE), no libSystem (ours has no arm64e slice).
#   make -C userland/a64etest          (in Ubuntu-26.04)
TC      ?= /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC      := $(TC)/bin/cc

all: a64etest

a64etest: a64etest.c
	$(CC) -arch arm64e -march=armv8.3-a+lse -static -nostdlib -fno-stack-protector -fno-builtin \
	    -e __start -O1 -o $@ $< -Wl,-adhoc_codesign

.PHONY: all
