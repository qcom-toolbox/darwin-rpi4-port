/* SPDX-License-Identifier: BSD-2-Clause
 * Tests xnu/a72/a72_stub.h: every atomic instruction it can replace runs once itself and once as a stub, from the
 * same state. All registers, SP, the flags, the memory around the place and the 128 bytes below SP have to be the
 * same afterwards. Then eight threads count with stubs on the same words.
 *   aarch64-linux-gnu-gcc -static -O2 -pthread -o t test.c && qemu-aarch64 -cpu max ./t [cases] */
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "../../xnu/a72/a72_stub.h"

/* The frame: SP points to x[] while the instruction runs; `red` lies right below it. */
struct frame { uint8_t low[512]; uint8_t red[128]; uint64_t x[32], nzcv, sp, old_sp, pad; };

/* Copied into a page of its own; `slot` becomes the instruction or a branch to its stub. */
__asm__(".text\n.globl h_begin, h_slot, h_end\nh_begin:\n"
    "stp x29, x30, [sp, #-160]!\n stp x19, x20, [sp, #16]\n stp x21, x22, [sp, #32]\n stp x23, x24, [sp, #48]\n"
    "stp x25, x26, [sp, #64]\n stp x27, x28, [sp, #80]\n mov x1, sp\n str x1, [x0, #272]\n mov sp, x0\n"
    "ldr x1, [sp, #256]\n msr nzcv, x1\n"
    "ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n"
    "ldp x8, x9, [sp, #64]\n ldp x10, x11, [sp, #80]\n ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n"
    "ldp x16, x17, [sp, #128]\n ldp x18, x19, [sp, #144]\n ldp x20, x21, [sp, #160]\n ldp x22, x23, [sp, #176]\n"
    "ldp x24, x25, [sp, #192]\n ldp x26, x27, [sp, #208]\n ldp x28, x29, [sp, #224]\n ldr x30, [sp, #240]\n"
    "h_slot: nop\n"
    "stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n"
    "stp x8, x9, [sp, #64]\n stp x10, x11, [sp, #80]\n stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n"
    "stp x16, x17, [sp, #128]\n stp x18, x19, [sp, #144]\n stp x20, x21, [sp, #160]\n stp x22, x23, [sp, #176]\n"
    "stp x24, x25, [sp, #192]\n stp x26, x27, [sp, #208]\n stp x28, x29, [sp, #224]\n str x30, [sp, #240]\n"
    "mrs x1, nzcv\n str x1, [sp, #256]\n mov x1, sp\n str x1, [sp, #264]\n ldr x1, [sp, #272]\n mov sp, x1\n"
    "ldp x19, x20, [sp, #16]\n ldp x21, x22, [sp, #32]\n ldp x23, x24, [sp, #48]\n ldp x25, x26, [sp, #64]\n"
    "ldp x27, x28, [sp, #80]\n ldp x29, x30, [sp], #160\n ret\nh_end:\n");
extern char h_begin[], h_slot[], h_end[];

static uint32_t *page[2];               /* 0: the instruction; 1: the stub */
static uint64_t rnd_state = 88172645463325252ull;
static uint64_t rnd(void) { rnd_state ^= rnd_state << 13; rnd_state ^= rnd_state >> 7; return rnd_state ^= rnd_state << 17; }

static uint32_t *new_page(void)
{
	uint32_t *p = mmap(0, 65536, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	memcpy(p, h_begin, h_end - h_begin);
	return p;
}

static void put(uint32_t *p, uint32_t w, bool stub, unsigned where)
{
	uint32_t *slot = p + (h_slot - h_begin) / 4, *at = p + where;
	if (stub) {
		if (!a72_stub(w, (uintptr_t)slot, (uintptr_t)at, at)) { printf("FAIL: no stub for %08x\n", w); exit(1); }
		*slot = a72_branch((uintptr_t)slot, (uintptr_t)at);
	} else {
		*slot = w;
	}
	__builtin___clear_cache((char *)p, (char *)p + 65536);
}

static uint64_t counters[4];
static void *count(void *arg)
{
	/* page 2: LDADDAL x1, xzr, [x0]; page 3: CASAL w2, w3, [x0] in a loop */
	uint32_t **p = arg;
	struct frame f;
	for (int i = 0; i < 20000; i++) {
		memset(&f, 0, sizeof f);
		f.x[0] = (uintptr_t)&counters[0]; f.x[1] = 3;
		((void (*)(uint64_t *))p[0])(f.x);
		for (;;) {
			uint32_t seen = __atomic_load_n((uint32_t *)&counters[1], __ATOMIC_RELAXED);
			f.x[0] = (uintptr_t)&counters[1]; f.x[2] = seen; f.x[3] = seen + 1;
			((void (*)(uint64_t *))p[1])(f.x);
			if (f.x[2] == seen) break;
		}
	}
	return 0;
}

int main(int argc, char **argv)
{
	long cases = argc > 1 ? atol(argv[1]) : 20000, done = 0, stored = 0;
	static uint64_t mem[2][8] __attribute__((aligned(64)));
	page[0] = new_page(); page[1] = new_page();
	for (long i = 0; i < cases; i++) {
		static const uint8_t ops[5] = { 0, 1, 2, 3, 8 };
		uint32_t size = rnd() & 3, ar = rnd() & 3, rs = rnd() % 32, rt = rnd() % 32, rn = rnd() % 31, w, kind = rnd() % 6;
		if (rnd() % 4 == 0) rt = rs;
		if (rnd() % 8 == 0) rt = rn;
		if (rnd() % 8 == 0) rs = rn;
		if (kind == 5) w = size << 30 | 0x08A07C00 | (ar & 1) << 22 | (ar >> 1) << 15 | rs << 16 | rn << 5 | rt;
		else w = size << 30 | 0x38200000 | ar << 22 | rs << 16 | (uint32_t)ops[kind] << 12 | rn << 5 | rt;
		struct frame f[2];
		for (uint8_t *b = (uint8_t *)&f[0]; b < (uint8_t *)&f[1]; b++) *b = (uint8_t)rnd();
		for (int k = 0; k < 8; k++) mem[0][k] = rnd();
		unsigned off = (rnd() % (64 >> size)) << size;
		uint64_t now = 0, mask = size == 3 ? ~0ull : (1ull << (8 << size)) - 1;
		memcpy(&now, (char *)mem[0] + off, 1 << size);
		if (rs != 31 && rnd() % 2) f[0].x[rs] = (f[0].x[rs] & ~mask) | now;       /* CAS that stores; high bits stay odd */
		f[0].nzcv = (rnd() & 15) << 28;
		f[1] = f[0]; memcpy(mem[1], mem[0], sizeof mem[0]);
		for (int s = 0; s < 2; s++) {
			uint64_t before = rs == 31 ? 0 : f[s].x[rs];
			f[s].x[rn] = (uintptr_t)mem[s] + off;
			(void)before;
			put(page[s], w, s, 1024 + (rnd() % 64) * 10);
			((void (*)(uint64_t *))page[s])(f[s].x);
		}
		stored += memcmp((char *)mem[0] + off, &now, 1 << size) != 0;
		/* The two addresses differ: take that out of the registers that still hold them. */
		for (int k = 0; k < 31; k++) if (f[1].x[k] - (uintptr_t)mem[1] < 64) f[1].x[k] += (uintptr_t)mem[0] - (uintptr_t)mem[1];
		if ((rs == rn || rt == rn) && memcmp(mem[0], mem[1], sizeof mem[0])) continue;     /* the address itself was stored */
		bool same = !memcmp(f[0].x, f[1].x, 31 * 8) && f[0].nzcv == f[1].nzcv && !memcmp(f[0].red, f[1].red, 128) &&
		    !memcmp(mem[0], mem[1], sizeof mem[0]) && f[0].sp == (uintptr_t)f[0].x && f[1].sp == (uintptr_t)f[1].x;
		if (!same) {
			printf("FAIL: %08x (size %u rs %u rn %u rt %u) differs\n", w, size, rs, rn, rt);
			for (int k = 0; k < 31; k++) if (f[0].x[k] != f[1].x[k]) printf("  x%d %llx %llx\n", k, (long long)f[0].x[k], (long long)f[1].x[k]);
			return 1;
		}
		done++;
	}
	printf("PASS: %ld of %ld cases compared, all the same; memory changed in %ld\n", done, cases, stored);

	/* What it must refuse */
	static const uint32_t no[] = { 0xC8E0FFE1 /* CASAL [SP] */, 0xF82043E1 & ~0x3E0u /* LDSMAX */, 0x48207C82 /* CASP */,
	    0xF8BFC020 /* LDAPR */, 0xD503201F, 0xD65F03C0, 0xF9400000, 0 };
	for (unsigned i = 0; i < sizeof no / sizeof *no; i++) {
		if (a72_stub_possible(no[i])) { printf("FAIL: %08x taken for an atomic it can do\n", no[i]); return 1; }
	}
	printf("PASS: other instructions are refused\n");

	uint32_t *p[2] = { new_page(), new_page() };
	pthread_t t[8];
	put(p[0], 0xF8E1001F, true, 1024);                      /* LDADDAL x1, xzr, [x0] */
	put(p[1], 0x88E2FC03, true, 1024);                      /* CASAL w2, w3, [x0] */
	for (int i = 0; i < 8; i++) pthread_create(&t[i], 0, count, p);
	for (int i = 0; i < 8; i++) pthread_join(t[i], 0);
	bool ok = counters[0] == 8 * 20000 * 3 && counters[1] == 8 * 20000;
	printf("%s: eight threads: %llu of 480000, %llu of 160000\n", ok ? "PASS" : "FAIL", (long long)counters[0], (long long)counters[1]);
	return !ok;
}
