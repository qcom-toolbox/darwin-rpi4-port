// SPDX-License-Identifier: BSD-2-Clause
// M13: are 16 bytes written by one STP seen at once by an LDP on another CPU?
// The architecture promises that only from ARMv8.4 on (FEAT_LSE2). Apple's Objective-C runtime relies on it:
// cache_t::insert publishes { function, selector } with one STP, objc_msgSend reads them with one LDP, compares
// the selector and jumps to the function. Torn, that is a jump to address 0. The Cortex-A72 is ARMv8.0.
//
// Part 1 counts torn pairs: one process writes { n, n }, another reads. Part 2 runs objc_msgSend's own lookup
// (the same instructions) against a writer like cache_t::insert. Its reader dies if it jumps to 0.
// The kernel's correction (a72_patch.c) reaches this program only with the boot argument a72_patch=2.
// Static, raw system calls. Ends in about 20 s on the Pi. Exit status 0: part 2's reader lived.
#include <stdint.h>

static long sys6(long n, long a, long b, long c, long d, long e, long f, long *second)
{
	register long x16 __asm__("x16") = n, x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c;
	register long x3 __asm__("x3") = d, x4 __asm__("x4") = e, x5 __asm__("x5") = f;
	__asm__ volatile("svc #0x80" : "+r"(x0), "+r"(x1) : "r"(x16), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory", "cc");
	if (second) *second = x1;
	return x0;
}
static void die(long code) { for (;;) sys6(1, code, 0, 0, 0, 0, 0, 0); }
static void say(const char *s) { long n = 0; while (s[n]) n++; sys6(4, 1, (long)s, n, 0, 0, 0, 0); }
static void num(uint64_t v)
{
	char b[24], *p = b + 23;
	*p = 0;
	do { *--p = (char)('0' + v % 10); v /= 10; } while (v);
	say(p);
}
static long fork_(void) { long child, pid = sys6(2, 0, 0, 0, 0, 0, 0, &child); return child ? 0 : pid; }
static int wait_(long pid) { int status = 0; sys6(7, pid, (long)&status, 0, 0, 0, 0, 0); return status; }

static uint64_t ticks(void) { uint64_t t; __asm__ volatile("isb\n mrs %0, cntvct_el0" : "=r"(t)); return t; }

struct shared {
	uint64_t pair[2] __attribute__((aligned(128)));
	uint64_t bucket[4] __attribute__((aligned(128)));       // { function, selector } twice
	uint64_t stop __attribute__((aligned(128)));
	uint64_t reads, torn, first_old, hits, misses;
};

// Two processes write/read for about SECS; the writer ends when the reader has set stop.
#define SECS 2
#define RUNNING(s) (__atomic_load_n(&(s)->stop, __ATOMIC_RELAXED) == 0)

static void write_pairs(struct shared *s, int vector)
{
	for (uint64_t n = 1; RUNNING(s);) {
		for (int i = 0; i < 1000; i++, n++) {
			if (vector) __asm__ volatile("dup v0.2d, %1\n str q0, [%0]" :: "r"(s->pair), "r"(n) : "v0", "memory");
			else __asm__ volatile("stp %1, %1, [%0]" :: "r"(s->pair), "r"(n) : "memory");
		}
	}
	die(0);
}

static void read_pairs(struct shared *s, int vector, uint64_t end)
{
	uint64_t a, b;
	while (ticks() < end) {
		for (int i = 0; i < 1000; i++) {
			if (vector) __asm__ volatile("ldr q0, [%2]\n mov %0, v0.d[0]\n mov %1, v0.d[1]" : "=r"(a), "=r"(b) : "r"(s->pair) : "v0", "memory");
			else __asm__ volatile("ldp %0, %1, [%2]" : "=r"(a), "=r"(b) : "r"(s->pair) : "memory");
			if (a != b) { s->torn++; s->first_old += a < b; }
		}
		s->reads += 1000;
	}
	s->stop = 1;
}

// objc_msgSend from its LDR of the class's cache to the BRAB, as in XNU 26.5: x0 = object, x16 = class.
// The object's class is at x0; the cache (address of the buckets | mask << 48) at class + 16.
uint64_t lookup(void *object, uint64_t selector);
__asm__(
    ".text\n .p2align 6\n .globl _lookup\n"
    "_lookup:\n"
    "	ldr	x16, [x0]\n"
    "	ldr	x10, [x16, #0x10]\n"
    "	lsr	x11, x10, #48\n"
    "	and	x10, x10, #0xffffffffffff\n"
    "	eor	x12, x1, x1, lsr #7\n"
    "	and	w12, w12, w11\n"
    "	add	x13, x10, x12, lsl #4\n"
    "1:	ldp	x17, x9, [x13], #-16\n"
    "	cmp	x9, x1\n"
    "	b.ne	3f\n"
    "2:	eor	x10, x10, x1\n"
    "	eor	x10, x10, x16\n"
    "	brab	x17, x10\n"
    "3:	cbz	x9, 5f\n"
    "	cmp	x13, x10\n"
    "	b.hs	1b\n"
    "	add	x13, x10, w11, uxtw #4\n"
    "	add	x12, x10, x12, lsl #4\n"
    "4:	ldp	x17, x9, [x13], #-16\n"
    "	cmp	x9, x1\n"
    "	b.eq	2b\n"
    "	cmp	x9, #0\n"
    "	ccmp	x13, x12, #0, ne\n"
    "	b.hi	4b\n"
    "5:	mov	x0, #0\n"
    "	ret\n"
    ".globl _method\n"
    "_method:\n"
    "	mov	x0, #1\n"
    "	ret\n");
extern char method[];
#define SELECTOR 0x1000ULL              // (selector ^ selector >> 7) & 1 = 0: the first bucket

static void write_buckets(struct shared *s)
{
	while (RUNNING(s)) {
		for (int i = 0; i < 1000; i++) {
			// Empty again: the selector goes first, so that emptying cannot look like the fault.
			__asm__ volatile("str xzr, [%0, #8]\n dmb ish\n str xzr, [%0]\n dmb ish\n"
			    "stp %1, %2, [%0]\n dmb ish" :: "r"(s->bucket), "r"(method), "r"(SELECTOR) : "memory");
		}
	}
	die(0);
}

static void read_buckets(struct shared *s, uint64_t end)
{
	uint64_t cls[3] = { 0, 0, (uint64_t)s->bucket | 1ULL << 48 }, object[1] = { (uint64_t)cls };
	while (ticks() < end) {
		for (int i = 0; i < 1000; i++) {
			if (lookup(object, SELECTOR)) s->hits++; else s->misses++;
		}
	}
	die(0);
}

static int run(void)
{
	static const char *const names[4] = { "stp, ldp: ", "stp, ldr q: ", "str q, ldp: ", "str q, ldr q: " };
	struct shared *s = (struct shared *)sys6(197, 0, 0x4000, 3, 0x1001, -1, 0, 0);
	uint64_t hz;

	__asm__("mrs %0, cntfrq_el0" : "=r"(hz));
	for (int t = 0; t < 4; t++) {
		s->stop = s->reads = s->torn = s->first_old = 0;
		long pid = fork_();
		if (pid == 0) write_pairs(s, t >> 1);
		read_pairs(s, t & 1, ticks() + SECS * hz);
		wait_(pid);
		say("pairtest: "); say(names[t]); num(s->reads); say(" reads, "); num(s->torn); say(" torn (first half old: ");
		num(s->first_old); say(")\n");
	}
	s->stop = 0;
	long writer = fork_();
	if (writer == 0) write_buckets(s);
	long reader = fork_();
	if (reader == 0) read_buckets(s, ticks() + 2 * SECS * hz);
	int status = wait_(reader);
	s->stop = 1;
	wait_(writer);
	say("pairtest: objc lookup: "); num(s->hits); say(" hits, "); num(s->misses); say(" misses, ");
	if (status & 0x7f) { say("DIED with signal "); num((uint64_t)status & 0x7f); say("\n"); return 1; }
	say("alive\n");
	return 0;
}

// See u1btest.c: the kernel starts a static program with SP only 8-byte aligned.
void __attribute__((noreturn, used)) start_c(void) { die(run()); for (;;) ; }
__asm__(".text\n .p2align 2\n .globl __start\n__start:\n mov x9, sp\n and sp, x9, #-16\n b _start_c\n");
