# SPDX-License-Identifier: BSD-2-Clause
# M3 test payload: an arm64 MH_EXECUTE Mach-O that American Pi(e) loads as the "kernel".
CC      := clang-20
LD      := ld.lld-20
PYTHON  ?= python3

CFLAGS  := --target=aarch64-none-elf -mcpu=cortex-a72+nocrypto -mgeneral-regs-only -mstrict-align \
           -ffreestanding -fno-builtin -nostdlib -fno-pic -mcmodel=small \
           -fno-stack-protector -O2 -g -std=gnu11 -Wall -Wextra -Werror
ASFLAGS := --target=aarch64-none-elf -mcpu=cortex-a72+nocrypto

all: m3-hello.macho

m3-hello.elf: start.o main.o link.ld
	$(LD) -static -no-pie -T link.ld -o $@ start.o main.o

m3-hello.macho: m3-hello.elf ../../../tools/elf2macho.py
	$(PYTHON) ../../../tools/elf2macho.py $< $@

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

%.o: %.S
	$(CC) $(ASFLAGS) -c -o $@ $<

clean:
	rm -f *.o m3-hello.elf m3-hello.macho m3-hello-ld64.macho

.PHONY: all clean

# The same payload linked natively by ld64 (cctools-port, from pietoolchain-host; build in
# the Ubuntu-26.04 WSL distro after build/darwin-toolchain.sh). No elf2macho.py involved.
DARWIN_TC  ?= /usr/lib/pietoolchain/toolchain/prefix/bin
DCC        ?= clang-21
DCFLAGS    := --target=arm64-apple-macos26 -mcpu=cortex-a72+nocrypto -mkernel -mgeneral-regs-only \
              -mstrict-align -ffreestanding -fno-builtin -fno-stack-protector -O2 -std=gnu11 -Wall -Wextra -Werror
native: m3-hello-ld64.macho

start-macho.o: start-macho.S
	$(DCC) --target=arm64-apple-macos26 -c -o $@ $<
main-macho.o: main.c
	$(DCC) $(DCFLAGS) -c -o $@ $<
m3-hello-ld64.macho: start-macho.o main-macho.o
	$(DARWIN_TC)/aarch64-apple-darwin-ld -arch arm64 -F. -syslibroot /var/empty -platform_version macos 26.0 26.0 -static \
	    -e _start -pagezero_size 0x0 -image_base 0xfffffe0007004000 -o $@ start-macho.o main-macho.o

.PHONY: native
