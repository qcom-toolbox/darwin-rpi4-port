/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * M6: does work really run on all CPU cores?
 *  1. what the kernel reports: hw.ncpu, hw.activecpu;
 *  2. speedup: the same CPU-bound work with 1 thread, then N threads at once
 *     (N = hw.activecpu). With working SMP, N threads take about as long as 1;
 *     if everything ran on one core, they would take N times as long;
 *  3. cross-core correctness: N threads increment one shared counter with atomics
 *     (exclusive load/store loops on the Cortex-A72, which has no LSE) and another
 *     under a pthread mutex; both totals must be exact.
 * Output lines start with "M6:"; the last is PASS or FAIL.
 */
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/sysctl.h>
#include <time.h>

#define MAX_THREADS 16
#define WORK_ITERS  60000000ULL     /* about 0.1-0.3 s per thread on a Cortex-A72 */
#define COUNT_ITERS 1000000

static atomic_ullong shared_atomic;
static unsigned long long shared_mutex_count;
static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static volatile uint64_t sink[MAX_THREADS * 8];   /* one cache line per thread */

static double now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static void *work(void *arg)
{
	uintptr_t id = (uintptr_t)arg;
	uint64_t x = 0x9e3779b97f4a7c15ULL ^ id;
	for (uint64_t i = 0; i < WORK_ITERS; i++) {     /* xorshift: pure ALU, no memory traffic */
		x ^= x << 13;
		x ^= x >> 7;
		x ^= x << 17;
	}
	sink[id * 8] = x;
	return NULL;
}

static void *count(void *arg)
{
	(void)arg;
	for (int i = 0; i < COUNT_ITERS; i++) {
		atomic_fetch_add_explicit(&shared_atomic, 1, memory_order_relaxed);
		pthread_mutex_lock(&mtx);
		shared_mutex_count++;
		pthread_mutex_unlock(&mtx);
	}
	return NULL;
}

static double run(void *(*fn)(void *), int n)
{
	pthread_t t[MAX_THREADS];
	double t0 = now_ms();
	for (int i = 0; i < n; i++) {
		if (pthread_create(&t[i], NULL, fn, (void *)(uintptr_t)i) != 0) {
			printf("M6: pthread_create failed\n");
			exit(1);
		}
	}
	for (int i = 0; i < n; i++) {
		pthread_join(t[i], NULL);
	}
	return now_ms() - t0;
}

static int sysctl_int(const char *name)
{
	int v = -1;
	size_t len = sizeof(v);
	return sysctlbyname(name, &v, &len, NULL, 0) == 0 ? v : -1;
}

int main(int argc, char **argv)
{
	int ncpu = sysctl_int("hw.ncpu"), active = sysctl_int("hw.activecpu");
	int n = argc > 1 ? atoi(argv[1]) : active;
	double need = argc > 2 ? atof(argv[2]) : 0.75 * (n > 0 ? n : 1);   /* minimum speedup for PASS */
	if (n < 1 || n > MAX_THREADS) {
		n = 1;
	}
	printf("M6: hw.ncpu = %d, hw.activecpu = %d, threads = %d\n", ncpu, active, n);

	double t1 = run(work, 1);
	double tn = run(work, n);
	double speedup = n * t1 / tn;   /* n times the work in tn, against 1 work in t1 */
	printf("M6: 1 thread: %.0f ms; %d threads: %.0f ms; speedup %.2f (ideal %d)\n", t1, n, tn, speedup, n);

	run(count, n);
	unsigned long long want = (unsigned long long)n * COUNT_ITERS;
	unsigned long long got_a = atomic_load(&shared_atomic);
	printf("M6: atomic counter %llu / %llu, mutex counter %llu / %llu\n", got_a, want, shared_mutex_count, want);

	int ok = active == n && speedup >= need && got_a == want && shared_mutex_count == want;
	printf("M6: %s (speedup >= %.2f needed, exact counters)\n", ok ? "PASS" : "FAIL", need);
	return ok ? 0 : 1;
}
