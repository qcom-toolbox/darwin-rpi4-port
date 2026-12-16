/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * M3 test payload: proves American Pi(e) loaded a Mach-O, entered it at EL1 and
 * handed it a valid boot_args and Apple device tree. Prints over the PL011 that
 * American Pi(e) already set up, then idles.
 *
 * Limitation: the UART address is fixed (Pi 4 UART0 in the default low-peripheral
 * map, also QEMU raspi4b's); a real kernel finds it in the ADT.
 */
#include <stdint.h>
#include "../../../bootloader/american-pie/boot_args.h"

#define PL011_BASE  0xfe201000UL
#define PL011_DR    0x00
#define PL011_FR    0x18
#define FR_TXFF     (1u << 5)

static inline void mmio_w32(uint64_t a, uint32_t v) { *(volatile uint32_t *)a = v; }
static inline uint32_t mmio_r32(uint64_t a) { return *(volatile uint32_t *)a; }

static void putc_(char c)
{
	if (c == '\n') {
		putc_('\r');
	}
	while (mmio_r32(PL011_BASE + PL011_FR) & FR_TXFF) {
	}
	mmio_w32(PL011_BASE + PL011_DR, (uint8_t)c);
}

static void puts_(const char *s)
{
	while (*s) {
		putc_(*s++);
	}
}

static void puthex(uint64_t v)
{
	puts_("0x");
	for (int i = 60; i >= 0; i -= 4) {
		putc_("0123456789abcdef"[(v >> i) & 0xf]);
	}
}

static void putdec(uint64_t v)
{
	char b[21];
	int i = 20;
	b[i] = 0;
	do {
		b[--i] = (char)('0' + v % 10);
		v /= 10;
	} while (v);
	puts_(&b[i]);
}

static void kv(const char *k, uint64_t v)
{
	puts_("M3:   ");
	puts_(k);
	puts_(" = ");
	puthex(v);
	putc_('\n');
}

#define SYSREG(name) ({ uint64_t _v; __asm__ volatile("mrs %0, " #name : "=r"(_v)); _v; })

/* Apple device tree: node = u32 nprops, u32 nchildren, props, children.
 * prop = char name[32], u32 length (top bit is a flag), value padded to 4. */
static int str_eq(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++, b++;
	}
	return *a == *b;
}

static void dump_adt_root(const uint8_t *p)
{
	uint32_t nprops = *(const uint32_t *)p;
	uint32_t nchildren = *(const uint32_t *)(p + 4);
	puts_("M3: ADT root: ");
	putdec(nprops);
	puts_(" properties, ");
	putdec(nchildren);
	puts_(" children\n");
	p += 8;
	for (uint32_t i = 0; i < nprops && i < 32; i++) {
		const char *name = (const char *)p;
		uint32_t len = *(const uint32_t *)(p + 32) & 0x7fffffff;
		const char *val = (const char *)(p + 36);
		puts_("M3:   prop ");
		puts_(name);
		if (str_eq(name, "name") || str_eq(name, "model") || str_eq(name, "compatible")) {
			puts_(" = \"");
			puts_(val);                     /* first string of the value */
			puts_("\"");
		} else {
			puts_(" (");
			putdec(len);
			puts_(" bytes)");
		}
		putc_('\n');
		p += 36 + ((len + 3) & ~3u);
	}
}

void m3_main(const struct boot_args *ba)
{
	puts_("\nM3: hello from a Mach-O payload\n");
	puts_("M3: CurrentEL = EL");
	putdec((SYSREG(CurrentEL) >> 2) & 3);
	puts_(", SCTLR_EL1.M = ");
	putdec(SYSREG(sctlr_el1) & 1);
	puts_(" (MMU)\n");
	kv("x0 (boot_args pa)", (uint64_t)(uintptr_t)ba);
	kv("MIDR_EL1", SYSREG(midr_el1));
	kv("ID_AA64MMFR0_EL1", SYSREG(id_aa64mmfr0_el1));
	kv("ID_AA64ISAR0_EL1", SYSREG(id_aa64isar0_el1));
	kv("ID_AA64ISAR1_EL1", SYSREG(id_aa64isar1_el1));

	puts_("M3: boot_args Revision ");
	putdec(ba->Revision);
	puts_(" Version ");
	putdec(ba->Version);
	putc_('\n');
	kv("virtBase", ba->virtBase);
	kv("physBase", ba->physBase);
	kv("memSize", ba->memSize);
	kv("topOfKernelData", ba->topOfKernelData);
	kv("deviceTreeP", ba->deviceTreeP);
	kv("deviceTreeLength", ba->deviceTreeLength);
	kv("Video.v_baseAddr", ba->Video.v_baseAddr);
	puts_("M3:   CommandLine = \"");
	puts_(ba->CommandLine);
	puts_("\"\n");

	int ok = ba->Revision == kBootArgsRevision2 && ba->Version == kBootArgsVersion2 &&
	    ba->deviceTreeP >= ba->virtBase && ba->deviceTreeLength >= 8;
	if (ok) {
		uint64_t dt_pa = ba->deviceTreeP - ba->virtBase + ba->physBase;
		dump_adt_root((const uint8_t *)(uintptr_t)dt_pa);
	}
	puts_(ok ? "M3: PASS: boot_args and ADT look valid\n" : "M3: FAIL: boot_args check\n");
}
