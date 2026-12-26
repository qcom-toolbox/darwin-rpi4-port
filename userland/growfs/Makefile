# SPDX-License-Identifier: BSD-2-Clause
# growfs (see growfs.c). `make test` tries the partition table on the PC, on image files made for it.
#   wsl -d Ubuntu-26.04 -u root -- make -C userland/growfs
TC := /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC := $(TC)/bin/cc -mcpu=cortex-a72+nocrypto

growfs: growfs.c Makefile
	$(CC) -Os -Wall -fno-stack-protector -o $@ $< -Wl,-adhoc_codesign

test:
	bash test.sh
.PHONY: test
