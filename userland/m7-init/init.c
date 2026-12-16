/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * M7 PID 1: a static Darwin arm64 executable installed as /sbin/launchd on the
 * HFS+ RAM-disk root. No dyld, no libSystem: raw BSD syscalls (svc #0x80,
 * number in x16, carry flag set on error). It proves the kernel mounted the
 * root, exec'd a user program, and that syscalls, devfs and the timer work.
 * PID 1 must never exit (the kernel panics), so it ends in a heartbeat loop.
 */
#include <stdint.h>

#define SYS_exit         1
#define SYS_write        4
#define SYS_open         5
#define SYS_getpid       20
#define SYS_getppid      39
#define SYS_select       93
#define SYS_gettimeofday 116
#define O_RDWR           0x0002
#define O_NOCTTY         0x20000

struct timeval32 { int64_t tv_sec; int32_t tv_usec; };

static long sys3(long n, long a, long b, long c)
{
	register long x16 __asm__("x16") = n;
	register long x0 __asm__("x0") = a;
	register long x1 __asm__("x1") = b;
	register long x2 __asm__("x2") = c;
	register long carry __asm__("x3");
	__asm__ volatile("svc #0x80\n\tcset %3, cs"
	    : "+r"(x0), "+r"(x1), "+r"(x2), "=r"(carry)
	    : "r"(x16)
	    : "memory", "cc", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12",
	      "x13", "x14", "x15", "x17");
	return carry ? -x0 : x0;
}

static long sys5(long n, long a, long b, long c, long d, long e)
{
	register long x16 __asm__("x16") = n;
	register long x0 __asm__("x0") = a;
	register long x1 __asm__("x1") = b;
	register long x2 __asm__("x2") = c;
	register long x3 __asm__("x3") = d;
	register long x4 __asm__("x4") = e;
	__asm__ volatile("svc #0x80"
	    : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4)
	    : "r"(x16)
	    : "memory", "cc", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12",
	      "x13", "x14", "x15", "x17");
	return x0;
}

static int out = 1;

static unsigned long slen(const char *s)
{
	unsigned long n = 0;
	while (s[n]) {
		n++;
	}
	return n;
}

static void puts_(const char *s)
{
	sys3(SYS_write, out, (long)s, (long)slen(s));
}

static void putdec(long v)
{
	char b[24];
	int i = 23;
	int neg = v < 0;
	unsigned long u = neg ? (unsigned long)-v : (unsigned long)v;
	b[i] = 0;
	do {
		b[--i] = (char)('0' + u % 10);
		u /= 10;
	} while (u);
	if (neg) {
		b[--i] = '-';
	}
	puts_(&b[i]);
}

void start(void) __attribute__((noreturn, used));
void start(void)
{
	long fd = sys3(SYS_open, (long)"/dev/console", O_RDWR | O_NOCTTY, 0);
	if (fd >= 0) {
		out = (int)fd;
	}
	puts_("\nM7: PID 1 running from the HFS+ RAM disk (/sbin/launchd)\n");
	puts_("M7: /dev/console fd ");
	putdec(fd);
	puts_(", pid ");
	putdec(sys3(SYS_getpid, 0, 0, 0));
	puts_(", ppid ");
	putdec(sys3(SYS_getppid, 0, 0, 0));
	puts_("\n");

	for (int n = 1;; n++) {
		struct timeval32 tv = { 1, 0 };
		sys5(SYS_select, 0, 0, 0, 0, (long)&tv);          /* sleep 1 s */
		if (n <= 3) {
			puts_("M7: heartbeat ");
			putdec(n);
			puts_("\n");
		}
		if (n == 3) {
			puts_("M7: PASS: root mounted, init exec'd, syscalls and timer work\n");
		}
	}
}
