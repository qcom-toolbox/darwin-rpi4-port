# SPDX-License-Identifier: BSD-2-Clause
# M10 network tools from Apple's network_cmds (Blueberry Pie port, pinned, with its Debian
# patch series applied): ifconfig, ping, route, built against the SDK and libSystem only
# (ping and route also link the project's own network_cmds_lib, built here from source).
# Sources, flags and library from blueberrypieos/network_cmds debian/rules (BSD-2-Clause,
# Copyright (c) 2026 The Blueberry Pie OS Authors). Build in Ubuntu-26.04: make -C userland/net
TC      ?= /usr/lib/pietoolchain/toolchain
SDK     ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC      := $(TC)/bin/cc
AR      := $(TC)/prefix/bin/aarch64-apple-darwin-libtool
SRC_REPO   := https://github.com/blueberrypieos/network_cmds
SRC_COMMIT := 22e2d04451f1dfef28fe829a67c574b1d95a4215
S       ?= /root/build/network_cmds
OBJ     := $(CURDIR)/obj

CFLAGS  := -arch arm64 -mcpu=cortex-a72+nocrypto -isysroot $(SDK) -mmacosx-version-min=26.5 \
           -DTARGET_OS_EXCLAVECORE=0 -DTARGET_OS_EXCLAVEKIT=0 -Os -g -fno-common -fstack-protector-strong \
           -isystem $(SDK)/usr/local/include -Wno-deprecated-non-prototype \
           -I$(SDK)/System/Library/Frameworks/System.framework/PrivateHeaders -I$(S)/network_cmds_lib
LDFLAGS := -arch arm64 -isysroot $(SDK) -mmacosx-version-min=26.5 -Wl,-adhoc_codesign

IFCONFIG_SRCS := ifconfig.tproj/ifbond.c ifconfig.tproj/ifconfig.c ifconfig.tproj/ifmedia.c \
	ifconfig.tproj/ifvlan.c ifconfig.tproj/af_inet.c ifconfig.tproj/af_inet6.c \
	ifconfig.tproj/af_link.c ifconfig.tproj/ifbridge.c ifconfig.tproj/ifclone.c \
	ifconfig.tproj/iffake.c ifconfig.tproj/nexus.c
PING_SRCS  := ping.tproj/ping.c
ROUTE_SRCS := route.tproj/route.c
LIB_SRCS   := network_cmds_lib/network_cmds_lib.c network_cmds_lib/gmt2local.c

all: $(OBJ)/root/sbin/ifconfig $(OBJ)/root/sbin/ping $(OBJ)/root/sbin/route

$(S)/.fetched:
	[ -d $(S)/.git ] || git clone -q $(SRC_REPO) $(S)
	git -C $(S) checkout -q $(SRC_COMMIT)
	test "$$(git -C $(S) rev-parse HEAD)" = $(SRC_COMMIT)
	set -e; for p in $$(cat $(S)/debian/patches/series); do \
		patch -d $(S) -p1 -s -f -N --no-backup-if-mismatch < $(S)/debian/patches/$$p || \
		patch -d $(S) -p1 -s -f -R --dry-run < $(S)/debian/patches/$$p >/dev/null; done
	touch $@

$(OBJ)/%.o: $(S)/.fetched
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $(S)/$*.c -o $@

$(OBJ)/libnetwork_cmds_lib.a: $(patsubst %.c,$(OBJ)/%.o,$(LIB_SRCS))
	$(AR) -static -o $@ $^

$(OBJ)/root/sbin/ifconfig: $(patsubst %.c,$(OBJ)/%.o,$(IFCONFIG_SRCS))
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) $^ -o $@
$(OBJ)/root/sbin/ping: $(patsubst %.c,$(OBJ)/%.o,$(PING_SRCS)) $(OBJ)/libnetwork_cmds_lib.a
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) $^ -o $@
$(OBJ)/root/sbin/route: $(patsubst %.c,$(OBJ)/%.o,$(ROUTE_SRCS)) $(OBJ)/libnetwork_cmds_lib.a
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) $^ -o $@

clean:
	rm -rf $(OBJ)

.PHONY: all clean
