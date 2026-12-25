/* SPDX-License-Identifier: BSD-2-Clause
 * M14: does code that a program has just written run, and not what stood there before?
 *   jittest [rounds]     exit status 0: always the new code
 * Each round writes "return N" into 64 small functions and calls them, as a JavaScript engine does. First with XNU's
 * sys_icache_invalidate (enough on Apple's CPUs, whose instruction cache sees new data by itself), then with the data
 * cache written out before it, as the architecture asks for. */
#include <libkern/OSCacheControl.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

enum { kFunctions = 64, kStep = 64 };           /* words: 256 bytes each, 16 KB in all */
static sigjmp_buf back;
static void trap(int s) { siglongjmp(back, s); }

static void clean(void *p, size_t n)
{
	for (uintptr_t a = (uintptr_t)p & ~63ul; a < (uintptr_t)p + n; a += 64) __asm__ volatile("dc cvau, %0" :: "r"(a));
	__asm__ volatile("dsb ish");
}

int main(int argc, char **argv)
{
	int rounds = argc > 1 ? atoi(argv[1]) : 2000, failed = 0;
	size_t size = kFunctions * kStep * 4;
	uint32_t *code = mmap(0, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
	if (code == MAP_FAILED) { perror("jittest: mmap"); return 2; }
	signal(SIGILL, trap); signal(SIGSEGV, trap); signal(SIGBUS, trap); signal(SIGTRAP, trap);
	for (int way = 0; way < 2; way++) {
		volatile int old = 0, died = 0;
		uint64_t t = 0;
		for (volatile int r = 0; r < rounds; r++) {
			pthread_jit_write_protect_np(0);
			for (int i = 0; i < kFunctions; i++) {
				code[i * kStep] = 0xd503237f;                                   /* pacibsp, a hint on this CPU */
				code[i * kStep + 1] = 0x52800000 | ((r * 7 + i) & 0xffff) << 5; /* mov w0, #N */
				code[i * kStep + 2] = 0xd65f03c0;                               /* ret */
			}
			pthread_jit_write_protect_np(1);
			uint64_t t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
			if (way) clean(code, size);
			sys_icache_invalidate(code, size);
			t += clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t0;
			for (volatile int i = 0; i < kFunctions; i++) {
				if (sigsetjmp(back, 1)) died++;
				else if (((int (*)(void))(code + i * kStep))() != ((r * 7 + i) & 0xffff)) old++;
			}
		}
		printf("jittest: %-32s %d calls: %d ran old code, %d died; %llu us for 16 KB\n",
		    way ? "data cache written out first:" : "sys_icache_invalidate alone:", rounds * kFunctions, old, died, t / 1000 / rounds);
		if (!way) failed = old + died;
	}
	return failed != 0;
}
