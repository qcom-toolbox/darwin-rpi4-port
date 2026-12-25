# SPDX-License-Identifier: BSD-2-Clause
# M13: wsnogpu.dylib and cisw.dylib (arm64e, as the programs that load them are), each linked to Apple's framework through
# an empty stand-in.
#   wsl -d Ubuntu-26.04 -u root -- make -C userland/wsnogpu
TC := /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC := $(TC)/bin/cc -arch arm64e -march=armv8.3-a -fno-builtin -fno-stack-protector
STUB := $(TC)/bin/cc -arch arm64 -w -fno-builtin -dynamiclib
SKY := /System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/SkyLight
CI := /System/Library/Frameworks/CoreImage.framework/Versions/A/CoreImage
LIBC := /usr/lib/libSystem.B.dylib

# The stand-ins are only linked against. ld builds no library without libSystem, and our SDK's has no arm64e slice:
# so they are built as arm64 and then marked arm64e.
MARK := python3 -c 'import sys; f = open(sys.argv[1], "r+b"); f.seek(8); f.write(bytes([2, 0, 0, 0x80]))'
LINK = $(CC) -O1 -Wall -nostdlib -dynamiclib -install_name /usr/local/lib/$@ -o $@ $< $(word 2,$^) obj/sys.dylib -Wl,-adhoc_codesign

all: wsnogpu.dylib cisw.dylib

wsnogpu.dylib: wsnogpu.c obj/sky.dylib obj/sys.dylib nogpu.h Makefile
	$(LINK)
cisw.dylib: cisw.c obj/ci.dylib obj/sys.dylib nogpu.h Makefile
	$(LINK)

obj/sky.dylib: Makefile
	mkdir -p obj
	echo 'void SLXServer(void) {}' >obj/sky.c
	$(STUB) -install_name $(SKY) -o $@ obj/sky.c
	$(MARK) $@
obj/ci.dylib: Makefile
	mkdir -p obj
	echo 'const void *const kCIContextUseSoftwareRenderer = 0;' >obj/ci.c
	$(STUB) -install_name $(CI) -o $@ obj/ci.c
	$(MARK) $@
obj/sys.dylib: Makefile
	mkdir -p obj
	printf 'void write(void) {}\nvoid access(void) {}\nvoid sysctlbyname(void) {}\nvoid dladdr(void) {}\nchar binder __asm("dyld_stub_binder");\n' >obj/sys.c
	$(STUB) -install_name $(LIBC) -o $@ obj/sys.c
	$(MARK) $@

.PHONY: all
