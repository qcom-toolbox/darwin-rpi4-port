// SPDX-License-Identifier: BSD-2-Clause
// M12 U1 hardware diagnosis: the smallest static program (write + exit, raw syscalls). Built as
// static non-PIE (like a64etest/u1btest, which got SIGBUS on the real Pi 4) and as static PIE (like
// our working init), to tell executable loading apart from the emulated instructions.
static long sys3(long n, long a, long b, long c)
{
	register long x16 __asm__("x16") = n, x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c;
	__asm__ volatile("svc #0x80" : "+r"(x0) : "r"(x16), "r"(x1), "r"(x2) : "memory", "cc");
	return x0;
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
	sys3(4, 1, (long)"hwdiag: hello\n", 14);
#ifdef SPMIS
	/* s-spmis: a store through a misaligned SP. SIGBUS on a real A72; QEMU does not check. */
	__asm__ volatile("mov x9, sp\n sub sp, x9, #8\n str xzr, [sp]\n mov sp, x9" ::: "x9", "memory");
#endif
#ifdef FAULT
	*(volatile int *)0x10 = 1;      /* s-fault: checks the kernel's "a72: user fault" log line */
#endif
	sys3(1, 0, 0, 0);
	for (;;) { }
}

void __attribute__((naked, noreturn)) _start(void)
{
	__asm__ volatile("mov x9, sp\n and sp, x9, #0xfffffffffffffff0\n mov x29, xzr\n mov x30, xzr\n b " START_C);
}
