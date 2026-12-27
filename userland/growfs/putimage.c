/* SPDX-License-Identifier: BSD-2-Clause
 * putimage: writes a system's image, as it comes from tools/image_stream.py, into a partition of the Pi's drive.
 *   putimage disk0s3 < STREAM          checks the partition and the start of the stream, writes nothing
 *   putimage disk0s3 write < STREAM    writes every piece whose checksum is right, then reads all of them back
 * It has its own SHA-256 because Apple's libraries are of no use for this on the Pi 4: they use instructions that its
 * processor lacks, so gunzip gets 5 MB/s there, shasum 10 and openssl 1 (measured on 2026-12-27).
 *
 * The stream, all numbers little-endian: "PIEIMG1\n", size of the image (8 bytes); then pieces: offset (8), length (4),
 * kind (4), and for kind 1 (data) SHA-256 (32) and the bytes, at most 1 MiB; kind 0 is zeros without a limit, kind 2 the
 * end, with the SHA-256 of all headers and checksums before it. Pieces follow each other without gaps. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/disk.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/param.h>
#else
#include <sys/stat.h>
#endif

enum { kPiece = 1 << 20, kZeros = 0, kData = 1, kEnd = 2 };

struct sha { uint32_t h[8]; uint64_t n; uint8_t b[64]; };

static const uint32_t K[64] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
	0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
	0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
	0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
	0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
	0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
	0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

static uint32_t ror(uint32_t x, int n) { return x >> n | x << (32 - n); }

static void block(uint32_t *h, const uint8_t *p)
{
	uint32_t w[64], s[8];
	for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | p[4 * i + 1] << 16 | p[4 * i + 2] << 8 | p[4 * i + 3];
	for (int i = 16; i < 64; i++) {
		uint32_t a = w[i - 15], b = w[i - 2];
		w[i] = w[i - 16] + (ror(a, 7) ^ ror(a, 18) ^ a >> 3) + w[i - 7] + (ror(b, 17) ^ ror(b, 19) ^ b >> 10);
	}
	memcpy(s, h, 32);
	for (int i = 0; i < 64; i++) {
		uint32_t t = s[7] + (ror(s[4], 6) ^ ror(s[4], 11) ^ ror(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
		uint32_t u = (ror(s[0], 2) ^ ror(s[0], 13) ^ ror(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
		s[7] = s[6]; s[6] = s[5]; s[5] = s[4]; s[4] = s[3] + t; s[3] = s[2]; s[2] = s[1]; s[1] = s[0]; s[0] = t + u;
	}
	for (int i = 0; i < 8; i++) h[i] += s[i];
}

static void sha_start(struct sha *s)
{
	static const uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
	memcpy(s->h, h, 32);
	s->n = 0;
}

static void sha_add(struct sha *s, const void *data, size_t n)
{
	const uint8_t *p = data;
	for (; n && s->n % 64; n--) { s->b[s->n++ % 64] = *p++; if (s->n % 64 == 0) block(s->h, s->b); }
	for (; n >= 64; n -= 64, p += 64, s->n += 64) block(s->h, p);
	for (; n; n--) s->b[s->n++ % 64] = *p++;
}

static void sha_end(struct sha *s, uint8_t *out)
{
	uint64_t bits = s->n * 8;
	uint8_t pad[72] = { 0x80 };
	size_t n = (s->n % 64 < 56 ? 56 : 120) - s->n % 64;
	for (int i = 0; i < 8; i++) pad[n + i] = bits >> (56 - 8 * i);
	sha_add(s, pad, n + 8);
	for (int i = 0; i < 32; i++) out[i] = s->h[i / 4] >> (24 - 8 * (i % 4));
}

__attribute__((noreturn)) static void stop(const char *why) { fprintf(stderr, "putimage: STOP: %s%s%s\n", why, errno ? ": " : "", errno ? strerror(errno) : ""); exit(1); }
static uint64_t number(const uint8_t *p, int n) { uint64_t v = 0; while (n--) v = v << 8 | p[n]; return v; }

static void take(void *to, size_t n)
{
	for (uint8_t *p = to; n;) {
		ssize_t k = read(0, p, n);
		if (k < 0) stop("read the stream");
		if (!k) { errno = 0; stop("the stream ends too early"); }
		p += k; n -= k;
	}
}

static int open_partition(const char *name, int write, uint64_t *size)
{
	char path[1024];
#ifdef __APPLE__
	struct statfs *m;
	uint32_t bs = 0;
	uint64_t n = 0;
	errno = 0;
	if (strncmp(name, "disk", 4) || !strchr(name + 4, 's') || strchr(name, '/')) stop("name a partition, such as disk0s3");
	snprintf(path, sizeof(path), "/dev/%s", name);
	for (int i = getmntinfo(&m, MNT_NOWAIT); i-- > 0;) if (!strcmp(m[i].f_mntfromname, path)) { errno = 0; stop("this partition is in use"); }
	snprintf(path, sizeof(path), "/dev/r%s", name);
	int f = open(path, write ? O_RDWR | O_EXLOCK | O_NONBLOCK : O_RDONLY);
	if (f < 0) stop(path);
	if (ioctl(f, DKIOCGETBLOCKSIZE, &bs) || ioctl(f, DKIOCGETBLOCKCOUNT, &n)) stop("size of the partition");
	*size = n * bs;
#else
	struct stat s;
	snprintf(path, sizeof(path), "%s", name);
	int f = open(path, write ? O_RDWR : O_RDONLY);
	if (f < 0 || fstat(f, &s)) stop(path);
	*size = s.st_size;
#endif
	return f;
}

struct piece { uint64_t at; uint32_t zeros, n; uint8_t sum[32]; };        /* zeros: in pieces of kPiece, else data of n bytes */

int main(int argc, char **argv)
{
	int writing = argc == 3 && !strcmp(argv[2], "write");
	if (argc != 2 && !writing) { fprintf(stderr, "putimage PARTITION [write] < STREAM\n"); return 2; }
	uint8_t h[48], sum[32], *b, *none;
	uint64_t have, size, at = 0, sent = 0;
	int f = open_partition(argv[1], writing, &have);
	setvbuf(stdout, NULL, _IOLBF, 0);
	take(h, 16);
	errno = 0;
	if (memcmp(h, "PIEIMG1\n", 8)) stop("this is not an image stream");
	size = number(h + 8, 8);
	if (!size || size % 4096) stop("an image of an odd size");
	printf("image %.1f GB, %s %.1f GB\n", size / 1e9, argv[1], have / 1e9);
	if (size > have) stop("the partition is smaller than the image");
	if (!writing) { printf("CHECKED, nothing written\n"); return 0; }

	if (posix_memalign((void **)&b, 16384, kPiece) || posix_memalign((void **)&none, 16384, kPiece)) stop("memory");
	memset(none, 0, kPiece);
	size_t count = 0, room = 0;
	struct piece *list = NULL;
	struct sha all, one;
	sha_start(&all); sha_add(&all, h, 16);
	for (uint64_t told = 0;;) {
		take(h, 16);
		uint64_t from = number(h, 8);
		uint32_t n = number(h + 8, 4), kind = number(h + 12, 4);
		errno = 0;
		if (kind == kEnd) break;
		if (from != at || !n || n % 4096 || at + n > size || kind > kData || (kind == kData && n > kPiece)) stop("a piece that does not fit");
		sha_add(&all, h, 16);
		if (count == room && !(list = realloc(list, (room += 4096) * sizeof(*list)))) stop("memory");
		struct piece *p = &list[count++];
		p->at = at; p->n = n; p->zeros = kind == kZeros;
		if (kind == kData) {
			take(p->sum, 32);
			sha_add(&all, p->sum, 32);
			take(b, n);
			sha_start(&one); sha_add(&one, b, n); sha_end(&one, sum);
			errno = 0;
			if (memcmp(sum, p->sum, 32)) stop("a piece arrived damaged");
			if (pwrite(f, b, n, at) != (ssize_t)n) stop("write");
			sent += n;
		} else for (uint32_t k, i = 0; i < n; i += k) {
			k = n - i < kPiece ? n - i : kPiece;
			if (pwrite(f, none, k, at + i) != (ssize_t)k) stop("write");
		}
		at += n;
		if (at - told >= 1000000000) { told = at; printf("%.0f of %.0f GB\n", at / 1e9, size / 1e9); }
	}
	take(h + 16, 32);
	sha_end(&all, sum);
	errno = 0;
	if (at != size || number(h, 8) != size || memcmp(sum, h + 16, 32)) stop("the stream is not whole");
	if (fsync(f)) stop("fsync");
	printf("ok   written: %.1f GB, %.1f of them zeros. Reading back\n", size / 1e9, (size - sent) / 1e9);

	for (size_t i = 0; i < count; i++) for (uint32_t k, o = 0; o < list[i].n; o += k) {
		k = list[i].n - o < kPiece ? list[i].n - o : kPiece;
		if (pread(f, b, k, list[i].at + o) != (ssize_t)k) stop("read back");
		if (!list[i].zeros) { sha_start(&one); sha_add(&one, b, k); sha_end(&one, sum); }
		errno = 0;
		if (list[i].zeros ? memcmp(b, none, k) : memcmp(sum, list[i].sum, 32)) stop("the drive does not have what was written");
	}
	printf("ok   read back, the same\nSYSTEM WRITTEN\n");
	return close(f) != 0;
}
