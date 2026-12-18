# SPDX-License-Identifier: BSD-2-Clause
# M6 SMP test (/bin/smptest): compiled against the pietoolchain SDK, linked to libSystem.
TC      ?= /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC      := $(TC)/bin/cc

all: smptest

smptest: smptest.c
	$(CC) -mcpu=cortex-a72+nocrypto -O2 -Wall -Wextra -Werror -o $@ $< -Wl,-adhoc_codesign

clean:
	rm -f smptest

.PHONY: all clean
