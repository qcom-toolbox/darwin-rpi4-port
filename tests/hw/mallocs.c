// SPDX-License-Identifier: BSD-2-Clause
// Does malloc keep its memory in order? Threads take and give back blocks of all small sizes, each block filled with its
// own number and looked at before it goes. An error of malloc itself ends the program ("Incorrect checksum ...").
//   mallocs [SECONDS] [THREADS]
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { Blocks = 6000 };
static double end;
static _Atomic unsigned long rounds, wrong;
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

static void *work(void *arg) {
	uint64_t x = 88172645463325252ull * ((uintptr_t)arg + 1), **b = calloc(Blocks, sizeof(*b));
	uint32_t *n = calloc(Blocks, sizeof(*n));
	while (now() < end) {
		for (int phase = 0; phase < 2; phase++) {                       // fill up, then give nearly all back: whole pages get free
			for (int k = 0; k < Blocks * 2; k++) {
				x ^= x << 13, x ^= x >> 7, x ^= x << 17;
				uint32_t i = x % Blocks;
				if (b[i]) {
					for (uint32_t j = 0; j < n[i]; j++) if (b[i][j] != (uint64_t)(uintptr_t)&b[i][j]) { wrong++; break; }
					free(b[i]), b[i] = NULL;
				} else if (!phase || !(x >> 32 & 7)) {
					uint32_t size = (x >> 40 & 3) ? 1 + (x >> 44) % 126 : 127 + (x >> 44) % 1900;     // in words: "tiny" up to 1008 bytes, then "small"
					if (!(b[i] = malloc(size * 8ull))) abort();
					n[i] = size;
					for (uint32_t j = 0; j < size; j++) b[i][j] = (uint64_t)(uintptr_t)&b[i][j];
				}
			}
			rounds++;
		}
	}
	return NULL;
}

int main(int argc, char **argv) {
	int threads = argc > 2 ? atoi(argv[2]) : 4;
	pthread_t t[16];
	end = now() + (argc > 1 ? atof(argv[1]) : 10);
	if (threads > 16) threads = 16;
	for (int i = 0; i < threads; i++) pthread_create(&t[i], NULL, work, (void *)(uintptr_t)i);
	for (int i = 0; i < threads; i++) pthread_join(t[i], NULL);
	printf("mallocs: %lu rounds, %lu blocks changed: %s\n", rounds, wrong, wrong ? "FAIL" : "PASS");
	return wrong != 0;
}
