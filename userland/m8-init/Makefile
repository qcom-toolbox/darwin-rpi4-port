# SPDX-License-Identifier: BSD-2-Clause
# M8 PID 1 (installed as /sbin/launchd): static, as M7's. Build in the Ubuntu-26.04 WSL distro.
TC      ?= /usr/lib/pietoolchain/toolchain
DCC     ?= clang-21
LD      := $(TC)/prefix/bin/aarch64-apple-darwin-ld
CFLAGS  := --target=arm64-apple-macos26 -mcpu=cortex-a72+nocrypto -ffreestanding -fno-builtin \
           -fno-stack-protector -O2 -std=gnu11 -Wall -Wextra -Werror

all: launchd

init.o: init.c
	$(DCC) $(CFLAGS) -c -o $@ $<

launchd: init.o
	$(LD) -arch arm64 -platform_version macos 26.0 26.0 -F. -syslibroot /var/empty \
	    -static -pie -e _start -adhoc_codesign -o $@ init.o
	@# A static PIE gets no rebases applied: refuse any initialised pointer data.
	@if $(TC)/prefix/bin/aarch64-apple-darwin-otool -l $@ | grep -q 'sectname __const'; then \
		echo "launchd: has a __const section (pointer data that would stay unslid)" >&2; rm -f $@; exit 1; fi

# M12 U2: the same PID 1, running Apple's programs instead of ours.
init-u2.o: init.c
	$(DCC) $(CFLAGS) -DU2 -c -o $@ $<

launchd-u2: init-u2.o
	$(LD) -arch arm64 -platform_version macos 26.0 26.0 -F. -syslibroot /var/empty \
	    -static -pie -e _start -adhoc_codesign -o $@ init-u2.o

# M12 U3: the same PID 1, with Apple's /bin/sh on the console.
init-u3.o: init.c
	$(DCC) $(CFLAGS) -DU3 -c -o $@ $<

launchd-u3: init-u3.o
	$(LD) -arch arm64 -platform_version macos 26.0 26.0 -F. -syslibroot /var/empty \
	    -static -pie -e _start -adhoc_codesign -o $@ init-u3.o

clean:
	rm -f init.o launchd init-u2.o launchd-u2 init-u3.o launchd-u3

.PHONY: all clean
