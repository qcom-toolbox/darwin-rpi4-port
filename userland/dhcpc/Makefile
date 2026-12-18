# SPDX-License-Identifier: BSD-2-Clause
# M10: Blueberry Pie OS's DHCP client (blueberrypieos/dhcpc, pinned; BSD-2-Clause and ISC),
# built as its debian/rules does, against the SDK and libSystem only.
# Build in Ubuntu-26.04: make -C userland/dhcpc
TC      ?= /usr/lib/pietoolchain/toolchain
SDK     ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC      := $(TC)/bin/cc
SRC_REPO   := https://github.com/blueberrypieos/dhcpc
SRC_COMMIT := 0818ded04c90e823b1507185fa87fbf09580eaf8
S       ?= /root/build/dhcpc
OBJ     := $(CURDIR)/obj
CFLAGS  := -arch arm64 -mcpu=cortex-a72+nocrypto -isysroot $(SDK) -mmacosx-version-min=26.5 \
           -DTARGET_OS_EXCLAVECORE=0 -DTARGET_OS_EXCLAVEKIT=0 -Os -g -fno-common -fstack-protector-strong -Wall -Wextra
LDFLAGS := -arch arm64 -isysroot $(SDK) -mmacosx-version-min=26.5 -Wl,-adhoc_codesign

all: $(OBJ)/dhcpc

$(S)/.fetched:
	[ -d $(S)/.git ] || git clone -q $(SRC_REPO) $(S)
	git -C $(S) checkout -q $(SRC_COMMIT)
	test "$$(git -C $(S) rev-parse HEAD)" = $(SRC_COMMIT)
	touch $@

$(OBJ)/%.o: $(S)/.fetched
	@mkdir -p $(OBJ)
	$(CC) $(CFLAGS) -c $(S)/$*.c -o $@

$(OBJ)/dhcpc: $(OBJ)/dhcpc.o $(OBJ)/client.o $(OBJ)/msg.o $(OBJ)/state.o
	$(CC) $(LDFLAGS) $^ -o $@

clean:
	rm -rf $(OBJ)

.PHONY: all clean
