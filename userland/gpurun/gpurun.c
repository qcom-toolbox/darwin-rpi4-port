/* SPDX-License-Identifier: BSD-2-Clause
 * M14: run a job on the GPU (xnu/graphics/PIEV3D.cpp) from a text script on the standard input, one command a line.
 *   buffer A 4096            make buffer A (one letter), filled with zeros
 *   fill A 0xdeadbeef        fill it with one word
 *   words A 0x10 1 @B+4      32-bit words from byte 0x10 on; @B+4 is the GPU's address of byte 4 of buffer B, and
 *                            @B+4|6 the same with bits added
 *   bytes A 0 78 0c          bytes, in hexadecimal; addresses among them (@B+4) take four bytes
 *   copy|render|compute N... the job's words, in the order of the kernel's CopyJob, RenderJob, ComputeJob; the rest is 0
 *   print A 0 64             print 64 bytes of it as words
 *   expect A 0 N...          compare words; the exit status counts the differences
 *   count A 0x01000193       word number i becomes i times that
 *   same A 0 4096 N          4096 bytes from 0 on are all the word N
 *   row A 0 1024 64 512 256 N    the same for a part of a picture: from byte 0, rows of 1024 bytes, 64 of them,
 *                            in each 256 bytes from 512 on
 *   equal A B 4096           the first 4096 bytes of both are the same
 *   info                     what GPU this is
 * '#' starts a comment. */
#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct { uint8_t *at; uint64_t handle, address, size; } b[26];
static io_connect_t gpu;
static int line, bad;

static void stop(const char *why, int code)
{
	printf("gpurun: line %d: %s (0x%x)\n", line, why, code);
	exit(100);
}

static int buffer(const char *name)
{
	int i = name ? name[0] - 'A' : -1;
	if (i < 0 || i > 25 || !b[i].at) stop("no such buffer", i);
	return i;
}

static uint32_t value(const char *s, int base)
{
	uint32_t v = 0;
	char *end = (char *)s;
	if (*s == '@') {
		v = (uint32_t)b[buffer(s + 1)].address;
		end += 2;
		if (*end == '+') v += (uint32_t)strtoul(end + 1, &end, 0);
	} else {
		v = (uint32_t)strtoul(s, &end, base);
	}
	if (*end == '|') v |= (uint32_t)strtoul(end + 1, &end, 0);
	if (*end || end == s) stop("not a number", *s);
	return v;
}

/* Reports the first wrong word and how many there are; they count as one. */
static void same(int k, uint64_t from, uint64_t stride, uint64_t rows, uint64_t skip, uint64_t size, uint32_t want)
{
	uint64_t wrong = 0, first = 0;
	uint32_t v, seen = 0;
	if (!rows || from + (rows - 1) * stride + skip + size > b[k].size) stop("behind the buffer", k);
	for (uint64_t r = 0; r < rows; r++) {
		for (uint64_t i = 0; i < size; i += 4) {
			uint64_t at = from + r * stride + skip + i;
			memcpy(&v, b[k].at + at, 4);
			if (v != want && !wrong++) { first = at; seen = v; }
		}
	}
	if (wrong) printf("gpurun: line %d: %llu words wrong, first %c+0x%llx: %08x, not %08x\n", line, wrong, 'A' + k, first, seen, want);
	bad += wrong != 0;
}

static void job(uint32_t selector, uint32_t words, const uint32_t *in)
{
	uint64_t us = 0;
	uint32_t n = 1;
	for (int i = 0; i < 26; i++) if (b[i].at) IOConnectCallMethod(gpu, 7, &b[i].handle, 1, 0, 0, 0, 0, 0, 0);
	kern_return_t e = IOConnectCallMethod(gpu, selector, 0, 0, in, words * 4, &us, &n, 0, 0);
	for (int i = 0; i < 26; i++) if (b[i].at) IOConnectCallMethod(gpu, 7, &b[i].handle, 1, 0, 0, 0, 0, 0, 0);
	printf("gpurun: line %d: %s, %llu us (0x%x)\n", line, e ? "FAILED" : "done", us, e);
	bad += e != 0;
}

int main(void)
{
	static char text[65536], *w[8192];
	io_service_t s = IOServiceGetMatchingService(0, IOServiceMatching("PIEV3D"));
	if (!s) stop("no GPU driver", 0);
	kern_return_t e = IOServiceOpen(s, mach_task_self(), 0, &gpu);
	if (e) stop("the GPU does not open", e);
	while (fgets(text, sizeof(text), stdin)) {
		int n = 0;
		line++;
		text[strcspn(text, "#\r\n")] = 0;
		for (char *t = strtok(text, " \t"); t && n < 8192; t = strtok(0, " \t")) w[n++] = t;
		if (!n) continue;
		if (!strcmp(w[0], "info")) {
			uint32_t i[34] = {0};
			size_t size = sizeof(i);
			e = IOConnectCallMethod(gpu, 0, 0, 0, 0, 0, 0, 0, i, &size);
			printf("gpurun: V3D %u.%u.%u, %u QPUs, clock %u Hz, identity %08x %08x %08x %08x / %08x %08x %08x (0x%x)\n",
			    i[7] / 10, i[7] % 10, i[8], i[9], i[16], i[0], i[1], i[2], i[3], i[4], i[5], i[6], e);
			bad += e != 0;
		} else if (!strcmp(w[0], "buffer") && n == 3) {
			int k = w[1][0] - 'A';
			uint64_t in = value(w[2], 0), out[3] = {0};
			uint32_t count = 3;
			if (k < 0 || k > 25 || b[k].at) stop("buffers are A to Z, each made once", k);
			e = IOConnectCallMethod(gpu, 2, &in, 1, 0, 0, out, &count, 0, 0);
			if (e) stop("no buffer", e);
			mach_vm_address_t at = 0;
			mach_vm_size_t size = 0;
			e = IOConnectMapMemory64(gpu, (uint32_t)out[0], mach_task_self(), &at, &size, kIOMapAnywhere);
			if (e) stop("buffer not mapped", e);
			b[k].at = (uint8_t *)at;
			b[k].handle = out[0];
			b[k].address = out[1];
			b[k].size = size;
		} else if (n < 2) {
			stop("what?", n);
		} else if (!strcmp(w[0], "copy") || !strcmp(w[0], "render") || !strcmp(w[0], "compute")) {
			static const char *const names[] = {"copy", "render", "compute"};
			static const uint32_t words[] = {12, 7, 8};
			uint32_t in[12] = {0}, k = 0;
			while (strcmp(w[0], names[k])) k++;
			if ((uint32_t)n > words[k] + 1) stop("too many words", n);
			for (int i = 1; i < n; i++) in[i - 1] = value(w[i], 0);
			job(4 + k, words[k], in);
		} else if (!strcmp(w[0], "fill") && n == 3) {
			int k = buffer(w[1]);
			uint32_t v = value(w[2], 0);
			for (uint64_t i = 0; i + 4 <= b[k].size; i += 4) memcpy(b[k].at + i, &v, 4);
		} else if (!strcmp(w[0], "count") && n == 3) {
			int k = buffer(w[1]);
			for (uint32_t i = 0, v, m = value(w[2], 0); i < b[k].size / 4; i++) { v = i * m; memcpy(b[k].at + i * 4ul, &v, 4); }
		} else if (!strcmp(w[0], "same") && n == 5) {
			same(buffer(w[1]), value(w[2], 0), 0, 1, 0, value(w[3], 0), value(w[4], 0));
		} else if (!strcmp(w[0], "row") && n == 8) {
			same(buffer(w[1]), value(w[2], 0), value(w[3], 0), value(w[4], 0), value(w[5], 0), value(w[6], 0), value(w[7], 0));
		} else if (!strcmp(w[0], "equal") && n == 4) {
			int k = buffer(w[1]), o = buffer(w[2]);
			uint64_t size = value(w[3], 0), i = 0, wrong = 0, first = 0;
			if (size > b[k].size || size > b[o].size) stop("behind the buffer", k);
			for (; i < size; i += 4) if (memcmp(b[k].at + i, b[o].at + i, 4) && !wrong++) first = i;
			if (wrong) printf("gpurun: line %d: %llu words differ, first at 0x%llx\n", line, wrong, first);
			bad += wrong != 0;
		} else if (!strcmp(w[0], "words") || !strcmp(w[0], "bytes") || !strcmp(w[0], "expect")) {
			int k = buffer(w[1]), hex = w[0][0] == 'b';
			uint64_t at = n > 2 ? value(w[2], 0) : 0;
			for (int i = 3; i < n; i++) {
				uint32_t v = value(w[i], hex ? 16 : 0), size = hex && w[i][0] != '@' ? 1 : 4, old = 0;
				if (at + size > b[k].size) stop("behind the buffer", (int)at);
				memcpy(&old, b[k].at + at, size);
				if (w[0][0] != 'e') {
					memcpy(b[k].at + at, &v, size);
				} else if (old != v && bad++ < 16) {
					printf("gpurun: line %d: %s+0x%llx is %08x, not %08x\n", line, w[1], at, old, v);
				}
				at += size;
			}
		} else if (!strcmp(w[0], "print") && n == 4) {
			int k = buffer(w[1]);
			uint64_t from = value(w[2], 0), count = value(w[3], 0);
			for (uint64_t i = 0; i < count && from + i + 4 <= b[k].size; i += 4) {
				uint32_t v;
				memcpy(&v, b[k].at + from + i, 4);
				if (i % 32 == 0) printf("%s%s+%05llx:", i ? "\n" : "", w[1], from + i);
				printf(" %08x", v);
			}
			printf("\n");
		} else {
			stop("what?", n);
		}
	}
	printf("gpurun: %s, %d wrong\n", bad ? "FAIL" : "PASS", bad);
	return bad > 99 ? 99 : bad;
}
