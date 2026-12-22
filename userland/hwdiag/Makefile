# SPDX-License-Identifier: BSD-2-Clause
# M12 U1 hardware diagnosis (see hello.c); u1bprog = u1btest printing each test name first.
TC      ?= /usr/lib/pietoolchain/toolchain
export PIE_SDKROOT ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC      := $(TC)/bin/cc
FLAGS   := -arch arm64 -static -nostdlib -fno-stack-protector -fno-builtin -e __start -O1 -Wl,-adhoc_codesign

all: s-nopie s-pie s-fault s-spmis u1bprog

s-nopie: hello.c
	$(CC) $(FLAGS) -o $@ $<
s-pie: hello.c
	$(CC) $(FLAGS) -Wl,-pie -o $@ $<
s-fault: hello.c
	$(CC) $(FLAGS) -DFAULT -o $@ $<
s-spmis: hello.c
	$(CC) $(FLAGS) -DSPMIS -o $@ $<
u1bprog: ../u1btest/u1btest.c
	$(CC) $(FLAGS) -march=armv8.3-a+fp16+aes+sha2 -DPROGRESS -o $@ $<

.PHONY: all
