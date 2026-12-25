/* SPDX-License-Identifier: BSD-2-Clause
 * M14: how fast are the processor, its caches, the memory and the way into the kernel?
 *   cpubench            about 5 seconds
 * Clock: a chain of additions, one per cycle on the Cortex-A72. Delay: a chain of dependent loads through a buffer in
 * random order. For comparison, a Pi 4 at 1.5 GHz: 1500 MHz, 4 cycles in the first cache (32 KB), about 20 to 30 in the
 * second (1 MB), some 100 to 200 ns in memory; copying 2 to 3 GB/s. */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static double now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9; }

static double mhz(void)
{
	uint64_t n = 2000000, x = 0;            /* 100 additions each round, plus two instructions that run beside them */
	double t = now();
	__asm__ volatile("1: .rept 100\n add %1, %1, #1\n .endr\n subs %0, %0, #1\n b.ne 1b" : "+r"(n), "+r"(x) :: "cc");
	return x / (now() - t) / 1e6;
}

static void *spin(void *p) { *(double *)p = mhz(); return 0; }

int main(void)
{
	setvbuf(stdout, 0, _IOLBF, 0);
	uint32_t seed = 1;
	double f = mhz(), all[4];
	pthread_t t[4];
	printf("clock: %.0f MHz alone;", f);
	for (int i = 0; i < 4; i++) pthread_create(&t[i], 0, spin, &all[i]);
	for (int i = 0; i < 4; i++) pthread_join(t[i], 0);
	printf(" four at once: %.0f %.0f %.0f %.0f MHz\n", all[0], all[1], all[2], all[3]);

	size_t most = 64 << 20;
	char *a = mmap(0, most, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0), *b = mmap(0, most, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
	double t0 = now();
	for (size_t i = 0; i < most; i += 4096) a[i] = 1;
	printf("first touch of 64 MB: %.2f us for each 4 KB, page size %d\n", (now() - t0) * 1e6 / (most / 4096), getpagesize());
	memset(a, 1, most);
	memset(b, 2, most);
	for (size_t size = 16 << 10; size <= most; size *= 4) {
		size_t n = size / 64, *order = malloc(n * sizeof(size_t));
		for (size_t i = 0; i < n; i++) order[i] = i;
		for (size_t i = n - 1; i; i--) { seed = seed * 1664525 + 1013904223; size_t j = (seed >> 4) % i, k = order[i]; order[i] = order[j]; order[j] = k; }
		for (size_t i = 0; i < n; i++) *(void **)(a + order[i] * 64) = a + order[(i + 1) % n] * 64;
		free(order);
		void **p = (void **)a;
		size_t steps = size > 1 << 20 ? 1000000 : 3000000;
		for (size_t i = 0; i < n && i < steps; i++) p = *p;
		t0 = now();
		for (size_t i = 0; i < steps; i++) p = *p;
		double ns = (now() - t0) * 1e9 / steps;
		size_t rounds = (256ul << 20) / size;
		t0 = now();
		for (size_t i = 0; i < rounds; i++) { memcpy(b, a, size); __asm__ volatile("" :: "r"(b) : "memory"); }
		printf("%6zu KB: delay %6.1f ns (%5.1f cycles), copy %6.0f MB/s%s\n", size >> 10, ns, ns * f / 1000, rounds * size / (now() - t0) / 1e6, p ? "" : " ");
	}
	int n = 100000;
	t0 = now();
	for (int i = 0; i < n; i++) syscall(SYS_getppid);
	double s = now() - t0;
	int fd[2];
	char c = 0;
	pipe(fd);
	t0 = now();
	for (int i = 0; i < n / 10; i++) { write(fd[1], &c, 1); read(fd[0], &c, 1); }
	printf("system call: %.2f us; write and read one byte through a pipe: %.2f us\n", s * 1e6 / n, (now() - t0) * 1e6 / (n / 10));
	return 0;
}
