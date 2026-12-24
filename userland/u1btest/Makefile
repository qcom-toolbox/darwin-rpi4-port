# SPDX-License-Identifier: BSD-2-Clause
# M12 U1b reference test (AES, FP16, FCMLA, FCADD): static, no libSystem.
#   make -C userland/u1btest          (in Ubuntu-26.04)
TC      ?= /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC      := $(TC)/bin/cc

all: u1btest

u1btest: u1btest.c
	$(CC) -arch arm64 -march=armv8.5-a+fp16+aes+sha2 -static -nostdlib -fno-stack-protector -fno-builtin \
	    -e __start -O1 -o $@ $< -Wl,-adhoc_codesign

.PHONY: all

# The reference: the same source as a static Linux ELF, run under qemu-aarch64 -cpu max (user mode).
u1btest-linux: u1btest.c
	clang-21 --target=aarch64-linux-gnu -march=armv8.5-a+fp16+aes+sha2 -static -nostdlib -ffreestanding \
	    -fno-stack-protector -fno-builtin -O1 -fuse-ld=lld -Wl,-e,_start -o $@ $<
