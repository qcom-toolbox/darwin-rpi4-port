/* SPDX-License-Identifier: BSD-2-Clause
 * For the rehearsal of "growfs volume ... shrink": puts files where the file system is going to be cut off, so that the
 * kernel has something to move. far DIR GIB: takes GIB for a moment (nothing is written), makes 2102 files of random
 * bytes behind it, 0.8 GB, and prints where on the partition they lie. */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>

static uint64_t r = 88172645463325252ULL;
static uint64_t buf[1 << 17];

static void stop(const char *s) { perror(s); exit(1); }
static void fill(void) { for (int i = 0; i < 1 << 17; i++) { r ^= r << 13; r ^= r >> 7; r ^= r << 17; buf[i] = r; } }

int main(int argc, char **argv)
{
	if (argc != 3) return 2;
	mkdir(argv[1], 0755);
	if (chdir(argv[1])) stop(argv[1]);
	int f = open("filler", O_RDWR | O_CREAT | O_EXCL, 0600);
	if (f < 0) stop("filler");
	for (int i = atoi(argv[2]); i > 0; i--) {
		fstore_t s = { F_ALLOCATEALL, F_PEOFPOSMODE, 0, 1LL << 30, 0 };
		if (fcntl(f, F_PREALLOCATE, &s)) stop("no room for the filler");
	}
	uint64_t low = ~0ULL, high = 0;
	for (int i = 0; i < 2102; i++) {
		char n[32];
		size_t size = i < 2 ? 300 << 20 : i < 102 ? (2 << 20) + i * 4097 : 5000 + i;
		snprintf(n, sizeof(n), "f%04d", i);
		int g = open(n, O_RDWR | O_CREAT | O_EXCL, 0644);
		if (g < 0) stop(n);
		if (i < 102) fill(); else buf[i % 600] += i;
		for (size_t at = 0; at < size;) {
			size_t k = size - at < sizeof(buf) ? size - at : sizeof(buf);
			if (write(g, buf, k) != (ssize_t)k) stop("write");
			at += k; buf[at >> 20 & 1023]++;
		}
		if (fsync(g)) stop("fsync");
		struct log2phys p = { 0 };
		lseek(g, 0, SEEK_SET);
		if (!fcntl(g, F_LOG2PHYS, &p)) {
			if ((uint64_t)p.l2p_devoffset < low) low = p.l2p_devoffset;
			if ((uint64_t)p.l2p_devoffset > high) high = p.l2p_devoffset;
		}
		close(g);
	}
	close(f);
	if (unlink("filler")) stop("filler");
	printf("far: 2102 files, on the drive between %.1f and %.1f GB\n", low / 1e9, high / 1e9);
	return 0;
}
