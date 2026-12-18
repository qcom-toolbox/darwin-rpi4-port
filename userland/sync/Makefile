# SPDX-License-Identifier: BSD-2-Clause
# G1: /bin/sync, Apple's system_cmds sync(8) (BSD licence), from Blueberry Pie's system_cmds at
# a pinned commit. The update job (/System/Library/LaunchDaemons/local.update.plist) runs it
# every 30 s, as our M8 init did itself.  Build in Ubuntu-26.04:  make -C userland/sync
TC      ?= /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC      := $(TC)/bin/cc
BUILD   ?= /root/build
SYSTEM_CMDS_COMMIT := 5617d9cb9e98520fe6ea491e4739a06023084f63
S       := $(BUILD)/system_cmds

all: sync

$(S)/sync/sync.c:
	[ -d $(S)/.git ] || git clone -q https://github.com/blueberrypieos/system_cmds $(S)
	git -C $(S) checkout -q $(SYSTEM_CMDS_COMMIT)
	test "$$(git -C $(S) rev-parse HEAD)" = $(SYSTEM_CMDS_COMMIT)

sync: $(S)/sync/sync.c
	$(CC) -mcpu=cortex-a72+nocrypto -O2 -Wall -Werror -D'__FBSDID(s)=' -o $@ $< -Wl,-adhoc_codesign

.PHONY: all
