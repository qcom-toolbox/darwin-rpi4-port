# SPDX-License-Identifier: BSD-2-Clause
# M14: jittest (see jittest.c).
#   wsl -d Ubuntu-26.04 -u root -- make -C userland/jittest
TC := /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC := $(TC)/bin/cc -mcpu=cortex-a72+nocrypto

jittest: jittest.c Makefile
	$(CC) -O1 -Wall -fno-stack-protector -o $@ $< -Wl,-adhoc_codesign
