/* SPDX-License-Identifier: BSD-2-Clause
 * fatput: replaces the contents of a file in the top folder of a FAT32 file system that is not mounted. For the Pi's boot
 * partition: our kernel has no FAT driver, but a new kernel should not need the drive carried to the PC.
 *   fatput DEVICE                    list the top folder
 *   fatput DEVICE get NAME > FILE    print a file
 *   fatput DEVICE put NAME < FILE    replace a file that is there already
 * "put" first writes the new contents into free clusters and reads them back. Only then does the folder entry change
 * over to them, in one sector; until that moment the old file is whole. The old clusters are freed at the end. If it is
 * interrupted, there are clusters in use that belong to no file, which fsck cleans up.
 * Both copies of the allocation table are kept the same. The date of the file stays. Uses whole 4096-byte blocks. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

enum { kBlock = 4096 };
static int disk;
static uint32_t cluster, clusters, tables, tableBytes, rootCluster, *table;
static uint64_t tableAt, dataAt, infoAt;

static void stop(const char *why) { fprintf(stderr, "fatput: %s%s%s\n", why, errno ? ": " : "", errno ? strerror(errno) : ""); exit(1); }
static uint32_t get(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }
static uint64_t place(uint32_t c) { return dataAt + (uint64_t)(c - 2) * cluster; }
static uint32_t next(uint32_t c) { return table[c] & 0x0fffffff; }
static int valid(uint32_t c) { return c >= 2 && c < clusters + 2; }

/* A raw device takes whole blocks only. */
static void transfer(int put, void *data, size_t size, uint64_t at)
{
	uint64_t from = at / kBlock * kBlock, to = (at + size + kBlock - 1) / kBlock * kBlock;
	uint8_t *b;
	if (posix_memalign((void **)&b, kBlock, to - from)) stop("no memory");
	for (uint64_t i = from; i < to && !(put && from == at && to == at + size); i += 1 << 20) {
		size_t n = to - i < 1 << 20 ? to - i : 1 << 20;
		if (pread(disk, b + (i - from), n, i) != (ssize_t)n) stop("read");
	}
	if (put) {
		memcpy(b + (at - from), data, size);
		for (uint64_t i = from; i < to; i += 1 << 20) {
			size_t n = to - i < 1 << 20 ? to - i : 1 << 20;
			if (pwrite(disk, b + (i - from), n, i) != (ssize_t)n) stop("write");
		}
	} else {
		memcpy(data, b + (at - from), size);
	}
	free(b);
}

static void open_volume(const char *path, int put)
{
	uint8_t b[512];
	disk = open(path, put ? O_RDWR : O_RDONLY);
	if (disk < 0) stop(path);
	transfer(0, b, 512, 0);
	uint32_t sector = get(b + 11, 2), reserved = get(b + 14, 2), sectors = get(b + 32, 4);
	tables = b[16];
	tableBytes = get(b + 36, 4) * sector;
	cluster = b[13] * sector;
	rootCluster = get(b + 44, 4);
	if (get(b + 510, 2) != 0xaa55 || memcmp(b + 82, "FAT32   ", 8) || (sector != 512 && sector != 4096) || !cluster || !tables || !tableBytes) stop("not FAT32");
	if (get(b + 40, 2) & 0x80) stop("only one allocation table is in use");
	tableAt = (uint64_t)reserved * sector;
	infoAt = (uint64_t)get(b + 48, 2) * sector;
	dataAt = tableAt + (uint64_t)tables * tableBytes;
	clusters = (uint32_t)(((uint64_t)sectors * sector - dataAt) / cluster);
	if ((uint64_t)(clusters + 2) * 4 > tableBytes) stop("allocation table too small");
	if (!(table = malloc(tableBytes))) stop("no memory");
	transfer(0, table, tableBytes, tableAt);
	uint32_t *other = malloc(tableBytes);
	for (uint32_t t = 1; t < tables; t++) {
		transfer(0, other, tableBytes, tableAt + (uint64_t)t * tableBytes);
		if (memcmp(other, table, tableBytes)) stop("the allocation tables differ: check the file system first");
	}
	free(other);
}

/* Finds the entry of a name (or prints all, without one). Returns where on the disk it is. */
static uint64_t find(const char *name, uint8_t entry[32])
{
	uint8_t *d = malloc(cluster);
	char longname[261] = "", shortname[13];
	uint32_t steps = 0;
	for (uint32_t c = rootCluster; valid(c); c = next(c)) {
		if (steps++ > clusters) stop("the folder has no end");
		transfer(0, d, cluster, place(c));
		for (uint32_t i = 0; i < cluster; i += 32) {
			uint8_t *e = d + i;
			if (!e[0]) { free(d); return 0; }
			if (e[0] == 0xe5) { longname[0] = 0; continue; }
			if (e[11] == 0x0f) {
				static const uint8_t at[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
				int n = (e[0] & 31) - 1;
				if (n < 0 || n > 19) continue;
				if (e[0] & 0x40) memset(longname, 0, sizeof(longname));
				for (int k = 0; k < 13; k++) {
					uint32_t u = get(e + at[k], 2);
					longname[n * 13 + k] = u == 0xffff ? 0 : u < 128 ? (char)u : '?';
				}
				continue;
			}
			int n = 0;
			for (int k = 0; k < 8 && e[k] != ' '; k++) shortname[n++] = e[k];
			if (e[8] != ' ') shortname[n++] = '.';
			for (int k = 8; k < 11 && e[k] != ' '; k++) shortname[n++] = e[k];
			shortname[n] = 0;
			if (!(e[11] & 8)) {
				const char *is = longname[0] ? longname : shortname;
				if (!name) printf("%10u %s%s\n", get(e + 28, 4), is, e[11] & 16 ? "/" : "");
				else if (!strcasecmp(name, is) || !strcasecmp(name, shortname)) {
					if (e[11] & 0x11) stop("a folder, or write-protected");
					memcpy(entry, e, 32);
					free(d);
					return place(c) + i;
				}
			}
			longname[0] = 0;
		}
	}
	free(d);
	return 0;
}

static void write_table(void)
{
	for (uint32_t t = 0; t < tables; t++) transfer(1, table, tableBytes, tableAt + (uint64_t)t * tableBytes);
	if (fsync(disk)) stop("fsync");
}

/* The file system keeps a count of its free clusters for show. Counted anew, if it is there. */
static void write_info(void)
{
	uint8_t b[512];
	uint32_t n = 0;
	transfer(0, b, 512, infoAt);
	if (!infoAt || get(b, 4) != 0x41615252 || get(b + 484, 4) != 0x61417272) return;
	for (uint32_t c = 2; c < clusters + 2; c++) n += !next(c);
	for (int k = 0; k < 4; k++) b[488 + k] = (uint8_t)(n >> 8 * k);
	transfer(1, b, 512, infoAt);
	if (fsync(disk)) stop("fsync");
}

int main(int argc, char **argv)
{
	uint8_t e[32];
	if (argc != 2 && argc != 4) { fprintf(stderr, "fatput DEVICE [get NAME > FILE | put NAME < FILE]\n"); return 2; }
	int put = argc == 4 && !strcmp(argv[2], "put");
	if (argc == 4 && !put && strcmp(argv[2], "get")) stop("get or put?");
	open_volume(argv[1], put);
	if (argc == 2) { find(0, e); return 0; }
	uint64_t at = find(argv[3], e);
	errno = 0;
	if (!at) stop("no such file");
	uint32_t first = get(e + 20, 2) << 16 | get(e + 26, 2), size = get(e + 28, 4), steps = 0;
	if (!put) {
		uint8_t *d = malloc(1 << 20);
		for (uint32_t c = first, run; size; c = next(c + run - 1)) {
			if (!valid(c)) stop("the file ends too early");
			for (run = 1; next(c + run - 1) == c + run && (run + 1) * cluster <= 1 << 20 && run * cluster < size; run++) { }
			uint32_t n = size < run * cluster ? size : run * cluster;
			transfer(0, d, run * cluster, place(c));
			if (fwrite(d, 1, n, stdout) != n) stop("output");
			size -= n;
		}
		return fflush(stdout) ? 1 : 0;
	}
	/* The whole new file into memory first: nothing is touched if the input breaks off. */
	uint32_t room = 1 << 20, length = 0;
	uint8_t *data = malloc(room);
	for (ssize_t n; (n = read(0, data + length, room - length)) != 0;) {
		if (n < 0) stop("input");
		length += n;
		if (length == room && !(data = realloc(data, room *= 2))) stop("no memory");
		if (room > 1u << 30) stop("too large");
	}
	if (!length) stop("no input");
	uint32_t need = (length + cluster - 1) / cluster, *mine = malloc(need * 4ul), n = 0;
	for (uint32_t c = 2; c < clusters + 2 && n < need; c++) if (!next(c)) mine[n++] = c;
	if (n < need) stop("not enough room");
	data = realloc(data, (size_t)need * cluster);
	memset(data + length, 0, (size_t)need * cluster - length);
	for (uint32_t i = 0; i < need; i++) table[mine[i]] = (table[mine[i]] & 0xf0000000) | (i + 1 < need ? mine[i + 1] : 0x0fffffff);
	write_table();
	/* Runs of neighbouring clusters in one go. */
	uint8_t *back = malloc((size_t)need * cluster);
	for (int reading = 0; reading < 2; reading++) {
		for (uint32_t i = 0, k; i < need; i = k) {
			for (k = i + 1; k < need && mine[k] == mine[k - 1] + 1; k++) { }
			transfer(!reading, (reading ? back : data) + (size_t)i * cluster, (size_t)(k - i) * cluster, place(mine[i]));
		}
		if (!reading && fsync(disk)) stop("fsync");
	}
	if (memcmp(data, back, (size_t)need * cluster)) stop("read back something else; the old file is still in place");
	uint8_t now[32];
	memcpy(now, e, 32);
	for (int k = 0; k < 4; k++) now[28 + k] = (uint8_t)(length >> 8 * k);
	now[26] = (uint8_t)mine[0]; now[27] = (uint8_t)(mine[0] >> 8); now[20] = (uint8_t)(mine[0] >> 16); now[21] = (uint8_t)(mine[0] >> 24);
	transfer(1, now, 32, at);
	if (fsync(disk)) stop("fsync");
	transfer(0, e, 32, at);
	if (memcmp(now, e, 32)) stop("the folder entry did not arrive");
	for (uint32_t c = first, after; valid(c) && steps++ <= clusters; c = after) {
		after = next(c);
		table[c] &= 0xf0000000;
	}
	write_table();
	write_info();
	printf("fatput: %s: %u bytes in %u clusters, was %u bytes in %u\n", argv[3], length, need, size, steps);
	return 0;
}
