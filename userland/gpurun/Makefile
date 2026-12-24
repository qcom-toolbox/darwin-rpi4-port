# SPDX-License-Identifier: BSD-2-Clause
# M14: gpurun (see gpurun.c).
#   wsl -d Ubuntu-26.04 -u root -- make -C userland/gpurun
TC := /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC := $(TC)/bin/cc -mcpu=cortex-a72+nocrypto

gpurun: gpurun.c Makefile
	$(CC) -Os -Wall -fno-stack-protector -o $@ $< -framework IOKit -Wl,-adhoc_codesign
