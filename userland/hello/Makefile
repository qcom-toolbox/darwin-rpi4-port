# SPDX-License-Identifier: BSD-2-Clause
# M8a dynamic hello: compiled against the pietoolchain SDK, linked with ld64 to libSystem.
TC      ?= /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC      := $(TC)/bin/cc

all: hello

hello: hello.c
	$(CC) -mcpu=cortex-a72+nocrypto -O2 -Wall -Wextra -Werror -o $@ $< -Wl,-adhoc_codesign

clean:
	rm -f hello

.PHONY: all clean
