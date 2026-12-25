# SPDX-License-Identifier: BSD-2-Clause
# M14, G5: gpuqueue (see gpuqueue.c).
#   wsl -d Ubuntu-26.04 -u root -- make -C userland/gpuqueue
TC := /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC := $(TC)/bin/cc -mcpu=cortex-a72+nocrypto

gpuqueue: gpuqueue.c Makefile
	$(CC) -Os -Wall -fno-stack-protector -o $@ $< -framework IOKit -framework CoreFoundation -Wl,-adhoc_codesign
