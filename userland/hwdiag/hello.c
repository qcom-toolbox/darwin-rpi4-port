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
void __attribute__((noreturn)) _start(void)
{
	sys3(4, 1, (long)"hwdiag: hello\n", 14);
#ifdef FAULT
	*(volatile int *)0x10 = 1;      /* s-fault: checks the kernel's "a72: user fault" log line */
#endif
	sys3(1, 0, 0, 0);
	for (;;) { }
}
