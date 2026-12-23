# SPDX-License-Identifier: BSD-2-Clause
# M13: gfxtest, linked to XNU's own frameworks through empty stand-in libraries (symbols.txt: names only).
#   wsl -d Ubuntu-26.04 -u root -- make -C userland/gfxtest
TC := /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC := $(TC)/bin/cc -mcpu=cortex-a72+nocrypto
LIBS := CoreFoundation IOSurface IOMobileFramebuffer
DYLIBS := $(LIBS:%=obj/%.dylib)

all: gfxtest wlist

wlist: wlist.c
	$(CC) -O1 -Wall -fno-stack-protector -o $@ $< -Wl,-adhoc_codesign

gfxtest: gfxtest.c $(DYLIBS)
	$(CC) -O1 -Wall -fno-stack-protector -fno-builtin -o $@ $< $(DYLIBS) -Wl,-adhoc_codesign

obj/%.dylib: symbols.txt Makefile
	mkdir -p obj
	awk '$$1 ~ /\/$*$$/ { for (i = 2; i <= NF; i++) print "char " substr($$i, 2) ";" }' symbols.txt >obj/$*.c
	$(CC) -fno-builtin -w -dynamiclib -install_name $$(awk '$$1 ~ /\/$*$$/ { print $$1 }' symbols.txt) -o $@ obj/$*.c
