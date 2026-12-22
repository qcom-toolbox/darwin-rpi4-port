// SPDX-License-Identifier: BSD-2-Clause
// M12 U1: a static arm64e program of our own (no libSystem: ours has no arm64e slice), built
// with pointer authentication and LSE atomics, to test the kernel's emulation of what the
// Cortex-A72 lacks. Raw syscalls (svc #0x80) for write and exit. No Apple binary involved.
//
//   cc -arch arm64e -march=armv8.3-a+lse -static -nostdlib -e _start -O1 ...
// On arm64e every non-leaf function signs its return address (PACIBSP / RETAB) and indirect
// calls are authenticated (BLRAA); with +lse, atomics compile to LDADDAL / CASAL.
#include <stdint.h>

static long sys3(long n, long a, long b, long c)
{
	register long x16 __asm__("x16") = n, x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c;
	__asm__ volatile("svc #0x80" : "+r"(x0) : "r"(x16), "r"(x1), "r"(x2) : "memory", "cc");
	return x0;
}
static void say(const char *s) { long n = 0; while (s[n]) n++; sys3(4, 1, (long)s, n); }   // write(1, …)
static void num(uint64_t v)
{
	char b[24]; int i = 23; b[i] = 0;
	do { b[--i] = '0' + v % 10; v /= 10; } while (v);
	say(b + i);
}

static uint64_t counter;                          // updated only through __atomic builtins
static int __attribute__((noinline)) add3(int x) { return x + 3; }
static int (*volatile fp)(int) = add3;           // indirect call: BLRAA on arm64e

int __attribute__((noinline)) run(void)
{
	uint64_t expect = 0;
	for (int i = 0; i < 1000; i++) {
		__atomic_fetch_add(&counter, 2, __ATOMIC_SEQ_CST);      // LDADDAL
		expect += 2;
	}
	uint64_t cur = __atomic_load_n(&counter, __ATOMIC_SEQ_CST);
	_Bool ok_cas = __atomic_compare_exchange_n(&counter, &cur, cur + 7, 0,
	    __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);                     // CASAL
	int r = fp(39);
	say("a64etest: fp(39) = "); num((uint64_t)r);
	say(", counter = "); num(__atomic_load_n(&counter, __ATOMIC_SEQ_CST));
	say(" (expect "); num(expect + 7); say("), cas "); say(ok_cas ? "ok" : "FAILED"); say("\n");
	int pass = r == 42 && __atomic_load_n(&counter, __ATOMIC_SEQ_CST) == expect + 7 && ok_cas;
	say(pass ? "a64etest: PASS\n" : "a64etest: FAIL\n");
	return pass ? 0 : 1;
}

// The kernel starts a static program with SP only 8-byte aligned (argc + envc + applec + 4 slots of
// 8 bytes, exec_copyout_strings). The real Cortex-A72 raises an SP alignment fault (SIGBUS) at the
// first stack access; QEMU does not check. So align SP before any C code (DEVLOG 2026-12-22).
#ifdef __linux__
#define START_C "start_c"
#else
#define START_C "_start_c"
#endif
void __attribute__((noreturn, used)) start_c(void)
{
	sys3(1, run(), 0, 0);                                    // exit
	for (;;) { }
}

void __attribute__((naked, noreturn)) _start(void)
{
	__asm__ volatile("mov x9, sp\n and sp, x9, #0xfffffffffffffff0\n mov x29, xzr\n mov x30, xzr\n b " START_C);
}
