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
	rm -f *.o m3-hello.elf m3-hello.macho

.PHONY: all clean
