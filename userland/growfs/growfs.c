/* SPDX-License-Identifier: BSD-2-Clause
 * growfs: gives the last partition of a drive the free space behind it, and then its file system the space of its
 * partition. The system may be running from it. In two steps, because the kernel reads the partition table at the start:
 *   growfs table DISK [grow OLD]     show the table (/dev/rdisk0); grow: keep the old first sector in the file OLD
 *   (restart)
 *   growfs volume PATH [grow]        show the sizes; grow: HFS+ with a journal only
 * Only the length in one entry of the table changes, never a start. To take it back before the second step, write OLD
 * to the first sector. MBR only. The second step is one journal transaction of the kernel's HFS driver.
 *
 * The other way round, to make room for another system behind the last partition, here the file system comes first:
 *   growfs volume PATH shrink MIB    HFS+ with a journal; the kernel moves what is in the way. 5 GB must stay free
 *   growfs table DISK split SLOT OLD the last partition ends where its file system does now (read from the drive);
 *                                    entry SLOT, whose old partition is given up, gets the space from there on
 *   (restart)
 *   growfs table DISK back OLD       writes the first sector kept in OLD again (then a restart, and volume ... grow) */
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
#define kLeast 1000000000ULL                            /* a new partition smaller than this makes no sense */
#define kSpare 5000000000ULL                            /* free space that a shrunk system must keep */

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

static uint32_t big(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

/* The sectors that the HFS+ file system of a partition takes, from its volume header; the copy at its end must agree.
 * 0 and the reason if there is none. */
static uint64_t volume_sectors(int disk, uint64_t from, const char **why)
{
	static uint8_t b[kBlock] __attribute__((aligned(kBlock)));
	if (pread(disk, b, kBlock, from * kSector) != kBlock) stop("read the volume header");
	const uint8_t *h = b + 1024;
	if (memcmp(h, "H+", 2) && memcmp(h, "HX", 2)) return *why = "no HFS+ in the last partition", 0;
	uint32_t size = big(h + 40), blocks = big(h + 44);
	if (size < kSector || size % kSector || !blocks) return *why = "a volume header that makes no sense", 0;
	uint64_t n = (uint64_t)blocks * (size / kSector);
	if (pread(disk, b, kBlock, (from + n - 8) * kSector) != kBlock) stop("read the second volume header");
	h = b + kBlock - 1024;
	if ((memcmp(h, "H+", 2) && memcmp(h, "HX", 2)) || big(h + 40) != size || big(h + 44) != blocks)
		return *why = "the volume header at the end of the file system does not agree", 0;
	return n;
}

static void put(uint8_t *p, uint64_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }

static void keep_sector(const char *keep, const uint8_t *b)
{
	int f = open(keep, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (f < 0 || write(f, b, kSector) != kSector || fsync(f) || close(f)) stop(keep);
}

static void write_table(int disk, const uint8_t *b)
{
	static uint8_t again[kBlock] __attribute__((aligned(kBlock)));
	if (pwrite(disk, b, kBlock, 0) != kBlock || fsync(disk)) stop("write");
	if (pread(disk, again, kBlock, 0) != kBlock || memcmp(b, again, kBlock)) stop("the drive does not have what was written");
}

/* Puts a kept first sector back. Only the partition table may differ, or it is another drive's. */
static int back(const char *path, const char *old)
{
	static uint8_t b[kBlock] __attribute__((aligned(kBlock)));
	uint8_t was[kSector + 1];
	int disk = open(path, O_RDWR | O_SHLOCK), f = open(old, O_RDONLY);
	if (disk < 0) stop(path);
	if (f < 0 || read(f, was, sizeof(was)) != kSector) stop(old);
	if (pread(disk, b, kBlock, 0) != kBlock) stop("read");
	errno = 0;
	if (was[510] != 0x55 || was[511] != 0xaa || memcmp(b, was, 446)) stop("the kept sector is not from this drive");
	memcpy(b, was, kSector);
	write_table(disk, b);
	printf("the old table is back. Restart\n");
	return 0;
}

enum what { kShow, kGrow, kSplit };

static int table(const char *path, enum what what, int slot, const char *keep)
{
	static uint8_t b[kBlock] __attribute__((aligned(kBlock)));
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
	uint8_t *e = b + 446 + 16 * last;
	if (what != kGrow) {
		const char *why = "the last partition is not HFS+";
		uint64_t cut = e[4] == 0xaf ? volume_sectors(disk, from[last], &why) : 0;
		if (!cut) { if (what == kShow) return 0; errno = 0; stop(why); }
		cut = from[last] + (cut + kStep - 1) / kStep * kStep;
		if (cut > to[last]) cut = to[last];
		printf("behind partition %d's file system: %.1f GB\n", last + 1, gb((to[last] - cut) * kSector));
		if (what == kShow) return 0;
		if (to[last] - cut < kLeast / kSector) stop("too little room there: shrink the file system first");
		uint8_t *n = b + 446 + 16 * slot;
		if (slot == last || n[0] || (n[4] && n[4] != 0xaf)) stop("this entry cannot be given up (the last one, one to boot from, or not HFS+)");
		keep_sector(keep, b);
		if (n[4]) printf("partition %d: given up (sector %llu to %llu stay as they are)\n", slot + 1, (unsigned long long)from[slot],
			(unsigned long long)to[slot]);
		put(e + 12, cut - from[last]);
		memcpy(n, "\0\xfe\xff\xff\xaf\xfe\xff\xff", 8);
		put(n + 8, cut);
		put(n + 12, to[last] - cut);
		write_table(disk, b);
		printf("partition %d: now %.1f GB, sector %llu to %llu\n", last + 1, gb((cut - from[last]) * kSector), (unsigned long long)from[last],
			(unsigned long long)cut);
		printf("partition %d: now %.1f GB, sector %llu to %llu. Restart before using it\n", slot + 1, gb((to[last] - cut) * kSector),
			(unsigned long long)cut, (unsigned long long)to[last]);
		return 0;
	}
	if (e[4] != 0xaf) stop("the last partition is not HFS+");
	if (end <= to[last]) stop("nothing to gain");

	keep_sector(keep, b);
	uint32_t n = (uint32_t)(end - from[last]);
	put(e + 12, n);
	write_table(disk, b);
	printf("partition %d: now %.1f GB, sector %llu to %llu. Restart, then: growfs volume\n", last + 1, gb((uint64_t)n * kSector),
		(unsigned long long)from[last], (unsigned long long)end);
	return 0;
}

static int volume(const char *path, int grow, uint64_t shrink)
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
	if (!grow && !shrink) return 0;
	errno = 0;
	if (shrink) {
		want = shrink;
		if (want >= now || want % s.f_bsize) stop("that is not smaller");
		if (now - want + kSpare > s.f_bfree * (uint64_t)s.f_bsize) stop("less than 5 GB would stay free");
	} else if (want <= now) stop("the volume fills its partition already");
	if (fsctl(s.f_mntonname, RESIZE_HFS, &want, 0)) stop("the file system kept its size");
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
	const char *verb = argc > 3 ? argv[3] : "", *end = "";
	if (argc > 2 && !strcmp(argv[1], "table")) {
		if (argc == 3) return table(argv[2], kShow, 0, NULL);
		if (argc == 5 && !strcmp(verb, "grow")) return table(argv[2], kGrow, 0, argv[4]);
		if (argc == 5 && !strcmp(verb, "back")) return back(argv[2], argv[4]);
		if (argc == 6 && !strcmp(verb, "split") && argv[4][0] >= '1' && argv[4][0] <= '4' && !argv[4][1])
			return table(argv[2], kSplit, argv[4][0] - '1', argv[5]);
	} else if (argc > 2 && !strcmp(argv[1], "volume")) {
		if (argc == 3 || (argc == 4 && !strcmp(verb, "grow"))) return volume(argv[2], argc == 4, 0);
		uint64_t mib = argc == 5 && !strcmp(verb, "shrink") ? strtoull(argv[4], (char **)&end, 10) : 0;
		if (mib && !*end) return volume(argv[2], 0, mib << 20);
	}
	fprintf(stderr, "growfs table DISK [grow OLD | split SLOT OLD | back OLD]\ngrowfs volume PATH [grow | shrink MIB]\n");
	return 2;
}
