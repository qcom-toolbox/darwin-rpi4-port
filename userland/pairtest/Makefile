# SPDX-License-Identifier: BSD-2-Clause
# M13: are STP/LDP pairs seen whole (see pairtest.c)? Static, no libSystem.
#   make -C userland/pairtest          (in Ubuntu-26.04)
TC      ?= /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC      := $(TC)/bin/cc

all: pairtest

pairtest: pairtest.c
	$(CC) -arch arm64 -march=armv8.5-a+fp16+aes+sha2 -static -nostdlib -fno-stack-protector -fno-builtin \
	    -e __start -O1 -o $@ $< -Wl,-adhoc_codesign

.PHONY: all

