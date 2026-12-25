# SPDX-License-Identifier: BSD-2-Clause
# M14: cpubench (see cpubench.c).
#   wsl -d Ubuntu-26.04 -u root -- make -C userland/cpubench
TC := /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC := $(TC)/bin/cc -mcpu=cortex-a72+nocrypto

cpubench: cpubench.c Makefile
	$(CC) -O2 -Wall -fno-stack-protector -o $@ $< -Wl,-adhoc_codesign
