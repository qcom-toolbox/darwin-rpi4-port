# SPDX-License-Identifier: BSD-2-Clause
# CF-free kextload (/sbin/kextload): libSystem only.
TC      ?= /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC      := $(TC)/bin/cc

all: kextload

kextload: kextload.c
	$(CC) -mcpu=cortex-a72+nocrypto -O2 -Wall -Wextra -Werror -o $@ $< -Wl,-adhoc_codesign

clean:
	rm -f kextload

.PHONY: all clean
