# SPDX-License-Identifier: BSD-2-Clause
# American Pi(e) (fork of pieboot 0.1.4): boot shim that starts xnu from Linux-style arm64 boot firmware
# (QEMU -kernel, U-Boot booti, Raspberry Pi firmware kernel8.img).

CC      := clang-20
LD      := ld.lld-20
OBJCOPY := llvm-objcopy-20

CFLAGS  := --target=aarch64-none-elf -mcpu=cortex-a53+nocrypto -mgeneral-regs-only -mstrict-align \
           -ffreestanding -fno-builtin -nostdlib -fPIE -fvisibility=hidden \
           -fno-stack-protector -fno-common -O2 -g -std=c11 \
           -Wall -Wextra -Werror -Wno-unused-parameter
ASFLAGS := --target=aarch64-none-elf -mcpu=cortex-a53+nocrypto -fPIE -g
LDFLAGS := -static -pie --no-dynamic-linker -z norelro -z noexecstack -T link.ld

OBJS := start.o main.o menu.o usbkbd.o fdt.o adt.o macho.o lib.o uart.o psci.o mbox.o timer.o fallback.o fbcon.o font.o pie.o led.o place.o \
        rkdisplay.o dwhdmi.o vop2ovl.o rkdsi.o dsipanel.o rgbpanel.o sundisplay.o

all: american-pie.bin

american-pie.elf: $(OBJS) link.ld
	$(LD) $(LDFLAGS) -o $@ $(OBJS)

american-pie.bin: american-pie.elf
	$(OBJCOPY) -O binary $< $@

%.o: %.c *.h
	$(CC) $(CFLAGS) -c -o $@ $<

%.o: %.S
	$(CC) $(ASFLAGS) -c -o $@ $<

# Host tests for menu.c's table and keys, place.c's placement of the kernel, vop2ovl.c's overlay,
# dsipanel.c's panel data and rkdsi.c's failure paths.
HOSTCC  ?= cc
test: menu-test place-test vop2ovl-test dsipanel-test rkdsi-test
	./menu-test
	./place-test
	./vop2ovl-test
	./dsipanel-test
	./rkdsi-test

menu-test: menu-test.c menu.c menu.h
	$(HOSTCC) -O2 -std=c11 -Wall -Wextra -Werror -DMENU_HOST_TEST -o $@ menu-test.c menu.c

place-test: place-test.c place.c place.h
	$(HOSTCC) -O2 -std=c11 -Wall -Wextra -Werror -o $@ place-test.c place.c

vop2ovl-test: vop2ovl-test.c vop2ovl.c vop2ovl.h
	$(HOSTCC) -O2 -std=c11 -Wall -Wextra -Werror -o $@ vop2ovl-test.c vop2ovl.c

dsipanel-test: dsipanel-test.c dsipanel.c dsipanel.h
	$(HOSTCC) -O2 -std=c11 -Wall -Wextra -Werror -o $@ dsipanel-test.c dsipanel.c

rkdsi-test: rkdsi-test.c rkdsi.c rkdsi.h fdt.c fdt.h lib.h place.h dsipanel.c dsipanel.h vop2ovl.c vop2ovl.h
	$(HOSTCC) -O2 -std=c11 -Wall -Wextra -Werror -o $@ rkdsi-test.c dsipanel.c vop2ovl.c

clean:
	rm -f *.o american-pie.elf american-pie.bin menu-test place-test vop2ovl-test dsipanel-test rkdsi-test

.PHONY: all clean test
