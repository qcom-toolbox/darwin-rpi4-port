/* SPDX-License-Identifier: BSD-2-Clause
 * growfs: gives the last partition of a drive the free space behind it, and then its file system the space of its
 * partition. The system may be running from it. In two steps, because the kernel reads the partition table at the start:
 *   growfs table DISK [grow OLD]     show the table (/dev/rdisk0); grow: keep the old first sector in the file OLD
 *   (restart)
 *   growfs volume PATH [grow]        show the sizes; grow: HFS+ with a journal only
 * Only the length in one entry of the table changes, never a start. To take it back before the second step, write OLD
 * to the first sector. MBR only. The second step is one journal transaction of the kernel's HFS driver. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __APPLE__
extern int fsctl(const char *path, unsigned long request, void *data, unsigned options);
#define BLOCK_SIZE_OF _IOR('d', 24, uint32_t)           /* DKIOCGETBLOCKSIZE */
#define BLOCKS_OF _IOR('d', 25, uint64_t)               /* DKIOCGETBLOCKCOUNT */
#define RESIZE_HFS _IOW('h', 2, uint64_t)               /* HFSIOC_RESIZE_VOLUME */
#else
#define O_SHLOCK 0                                      /* on the PC: the table of an image file, to test it */
#endif
enum { kSector = 512, kBlock = 4096, kStep = 2048 };    /* partitions end at a whole megabyte */

static _Noreturn void stop(const char *why) { fprintf(stderr, "growfs: %s%s%s\n", why, errno ? ": " : "", errno ? strerror(errno) : ""); exit(1); }
static uint32_t get(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static double gb(uint64_t bytes) { return bytes / 1e9; }

static uint64_t bytes_of(int f)
{
	struct stat s;
	if (fstat(f, &s)) stop("fstat");
	if (S_ISREG(s.st_mode)) return s.st_size;
#ifdef __APPLE__
	uint32_t size;
	uint64_t n;
	if (ioctl(f, BLOCK_SIZE_OF, &size) || ioctl(f, BLOCKS_OF, &n)) stop("size of the device");
	if (size != kSector) stop("not a drive with sectors of 512 bytes");
	return n * size;
#else
	stop("not a file");
	return 0;
#endif
}

static int table(const char *path, const char *keep)
{
	static uint8_t b[kBlock] __attribute__((aligned(kBlock))), again[kBlock] __attribute__((aligned(kBlock)));
	int disk = open(path, keep ? O_RDWR | O_SHLOCK : O_RDONLY), last = -1;
	if (disk < 0) stop(path);
	uint64_t sectors = bytes_of(disk) / kSector, from[4], to[4];
	if (pread(disk, b, kBlock, 0) != kBlock) stop("read");
	errno = 0;
	if (b[510] != 0x55 || b[511] != 0xaa) stop("no MBR");
	printf("%s: %llu sectors, %.1f GB\n", path, (unsigned long long)sectors, gb(sectors * kSector));
	for (int i = 0; i < 4; i++) {
		const uint8_t *e = b + 446 + 16 * i;
		from[i] = get(e + 8);
		to[i] = from[i] + get(e + 12);
		if (!e[4]) { from[i] = to[i] = 0; continue; }
		printf("  %d: type %02x, sector %llu to %llu, %.1f GB\n", i + 1, e[4], (unsigned long long)from[i], (unsigned long long)to[i],
			gb((to[i] - from[i]) * kSector));
		if (e[4] == 0xee) stop("a GPT drive");
		if (to[i] > sectors || from[i] == to[i] || !from[i]) stop("this entry makes no sense");
		for (int k = 0; k < i; k++) if (to[k] && from[i] < to[k] && from[k] < to[i]) stop("partitions overlap");
		if (last < 0 || from[i] > from[last]) last = i;
	}
	if (last < 0) stop("no partitions");
	uint64_t end = sectors / kStep * kStep;
	if (end - from[last] > UINT32_MAX) end = from[last] + UINT32_MAX / kStep * kStep;
	printf("free behind partition %d: %.1f GB\n", last + 1, end > to[last] ? gb((end - to[last]) * kSector) : 0);
	if (!keep) return 0;
	uint8_t *e = b + 446 + 16 * last;
	if (e[4] != 0xaf) stop("the last partition is not HFS+");
	if (end <= to[last]) stop("nothing to gain");

	int f = open(keep, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (f < 0 || write(f, b, kSector) != kSector || fsync(f) || close(f)) stop(keep);
	uint32_t n = (uint32_t)(end - from[last]);
	for (int i = 0; i < 4; i++) e[12 + i] = n >> 8 * i;
	if (pwrite(disk, b, kBlock, 0) != kBlock || fsync(disk)) stop("write");
	if (pread(disk, again, kBlock, 0) != kBlock || memcmp(b, again, kBlock)) stop("the drive does not have what was written");
	printf("partition %d: now %.1f GB, sector %llu to %llu. Restart, then: growfs volume\n", last + 1, gb((uint64_t)n * kSector),
		(unsigned long long)from[last], (unsigned long long)end);
	return 0;
}

static int volume(const char *path, int grow)
{
#ifdef __APPLE__
	struct statfs s;
	char raw[MAXPATHLEN];
	if (statfs(path, &s)) stop(path);
	errno = 0;
	if (strcmp(s.f_fstypename, "hfs") || strncmp(s.f_mntfromname, "/dev/disk", 9)) stop("not an HFS+ volume of a drive");
	snprintf(raw, sizeof(raw), "/dev/r%s", s.f_mntfromname + 5);
	int f = open(raw, O_RDONLY);
	if (f < 0) stop(raw);
	uint64_t part = bytes_of(f), now = s.f_blocks * (uint64_t)s.f_bsize, want = part / s.f_bsize * s.f_bsize;
	printf("%s on %s: volume %.1f GB (%.1f GB free), partition %.1f GB\n", s.f_mntonname, s.f_mntfromname, gb(now),
		gb(s.f_bfree * (uint64_t)s.f_bsize), gb(part));
	if (!grow) return 0;
	errno = 0;
	if (want <= now) stop("the volume fills its partition already");
	if (fsctl(s.f_mntonname, RESIZE_HFS, &want, 0)) stop("the file system did not grow");
	sync();
	if (statfs(path, &s)) stop(path);
	printf("now %.1f GB, %.1f GB free\n", gb(s.f_blocks * (uint64_t)s.f_bsize), gb(s.f_bfree * (uint64_t)s.f_bsize));
	return s.f_blocks * (uint64_t)s.f_bsize != want;
#else
	stop("on the Pi only");
	return 1;
#endif
}

int main(int argc, char **argv)
{
	int grow = argc > 3 && !strcmp(argv[3], "grow");
	if (argc > 2 && !strcmp(argv[1], "table") && (argc == 3 || (argc == 5 && grow))) return table(argv[2], grow ? argv[4] : NULL);
	if (argc > 2 && !strcmp(argv[1], "volume") && (argc == 3 || (argc == 4 && grow))) return volume(argv[2], grow);
	fprintf(stderr, "growfs table DISK [grow OLD] | growfs volume PATH [grow]\n");
	return 2;
}
