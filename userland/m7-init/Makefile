# SPDX-License-Identifier: BSD-2-Clause
# M7 PID 1 (installed as /sbin/launchd). Build in the Ubuntu-26.04 WSL distro.
TC      ?= /usr/lib/pietoolchain/toolchain
DCC     ?= clang-21
LD      := $(TC)/prefix/bin/aarch64-apple-darwin-ld
OTOOL   := $(TC)/prefix/bin/aarch64-apple-darwin-otool
CFLAGS  := --target=arm64-apple-macos26 -mcpu=cortex-a72+nocrypto -ffreestanding -fno-builtin \
           -fno-stack-protector -O2 -std=gnu11 -Wall -Wextra -Werror

all: launchd

init.o: init.c
	$(DCC) $(CFLAGS) -c -o $@ $<

# Static (no dyld, no libSystem), PIE with a hard __PAGEZERO as xnu requires of 64-bit
# programs, ad-hoc code signature.
launchd: init.o
	$(LD) -arch arm64 -platform_version macos 26.0 26.0 -F. -syslibroot /var/empty \
	    -static -pie -e _start -adhoc_codesign -o $@ init.o
	$(OTOOL) -hv $@

clean:
	rm -f init.o launchd

.PHONY: all clean
