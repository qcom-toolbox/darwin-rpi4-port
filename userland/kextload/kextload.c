/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * kextload (darwin-rpi4-port): load kernel extensions without CoreFoundation or IOKit.framework,
 * so that nothing on the root comes from prebuilt binaries (docs/M8-plan.md, ADR 0002).
 *
 *   kextload [-nv] -b BUNDLE.ID KEXT_DIR...
 *
 * The kernel's log of the load is printed with -v, or when the load fails.
 *
 * Every kext the load needs is named on the command line: the kernel's interface kexts
 * (System.kext/PlugIns/... for the com.apple.kpi.* and com.blueberrypieos.kpi.* libraries),
 * library kexts (IONetworkingFamily.kext) and the kext itself. They are sent together in an
 * mkext (version 2) archive with a Load request for BUNDLE.ID; the kernel links them with kxld,
 * starts the kext and, unless -n, starts IOKit matching for its personalities.
 *
 * The mkext 2 layout and the request keys follow Blueberry Pie OS's kext-tools (mkext.c,
 * kext.h; BSD-2-Clause, Copyright (c) 2026 The Blueberry Pie OS Authors):
 *   header  'MKXT', 'MOSX', length, Adler-32 (from the version field to the end),
 *           version 0x02002001, kext count, CPU type and subtype, then the plist's offset,
 *           compressed size (0) and size; all big-endian
 *   file    compressed size (0), size, the bytes; entries 8-byte aligned
 *   plist   (page-aligned, NUL-terminated XML) _MKEXTInfoDictionaries: each kext's
 *           Info.plist dictionary plus _MKEXTBundlePath, _MKEXTExecutableRelativePath and
 *           _MKEXTExecutable; "Kext Request Predicate" = Load; "Kext Request Arguments".
 * Here the plist is written as text: each Info.plist's top-level <dict> is copied as is and
 * the _MKEXT keys are inserted before its closing tag.
 */
#include <errno.h>
#include <fcntl.h>
#include <mach/host_priv.h>
#include <mach/mach.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MKEXT_MAGIC      0x4d4b5854u   /* 'MKXT' */
#define MKEXT_SIGNATURE  0x4d4f5358u   /* 'MOSX' */
#define MKEXT_VERSION_2  0x02002001u
#define MKEXT_HDR        44
#define MAX_KEXTS        32

struct buf { uint8_t *p; size_t len, cap; };

static void die(const char *fmt, const char *arg)
{
	fprintf(stderr, "kextload: ");
	fprintf(stderr, fmt, arg);
	fprintf(stderr, "\n");
	exit(1);
}

static void put(struct buf *b, const void *d, size_t n)
{
	if (b->len + n > b->cap) {
		b->cap = (b->len + n) * 2 + 4096;
		b->p = realloc(b->p, b->cap);
		if (!b->p) {
			die("%s", "out of memory");
		}
	}
	memcpy(b->p + b->len, d, n);
	b->len += n;
}

static void puts_b(struct buf *b, const char *s) { put(b, s, strlen(s)); }
static void pad(struct buf *b, size_t align) { while (b->len % align) put(b, "", 1); }

static void be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

static void put_be32(struct buf *b, uint32_t v) { uint8_t x[4]; be32(x, v); put(b, x, 4); }

static uint32_t adler32(const uint8_t *p, size_t len)
{
	uint32_t a = 1, s = 0;
	while (len > 0) {
		size_t n = len < 5552 ? len : 5552;
		len -= n;
		while (n--) { a += *p++; s += a; }
		a %= 65521; s %= 65521;
	}
	return s << 16 | a;
}

static char *read_file(const char *path, size_t *len)
{
	int fd = open(path, O_RDONLY);
	struct stat st;
	if (fd < 0 || fstat(fd, &st) != 0) {
		if (fd >= 0) close(fd);
		return NULL;
	}
	char *d = malloc((size_t)st.st_size + 1);
	if (!d || read(fd, d, (size_t)st.st_size) != st.st_size) {
		close(fd); free(d);
		return NULL;
	}
	close(fd);
	d[st.st_size] = 0;
	*len = (size_t)st.st_size;
	return d;
}

/* The <string> value after <key>KEY</key> in an XML plist (first occurrence), or NULL. */
static char *plist_string(const char *xml, const char *key)
{
	char pat[128];
	snprintf(pat, sizeof(pat), "<key>%s</key>", key);
	const char *k = strstr(xml, pat);
	if (!k) return NULL;
	const char *s = strstr(k + strlen(pat), "<string>");
	if (!s) return NULL;
	s += 8;
	const char *e = strstr(s, "</string>");
	if (!e) return NULL;
	return strndup(s, (size_t)(e - s));
}

/* The span of the top-level <dict> ... </dict> of an Info.plist (after <plist ...>). */
static int top_dict(const char *xml, const char **start, const char **end)
{
	const char *pl = strstr(xml, "<plist");
	*start = pl ? strstr(pl, "<dict>") : NULL;
	const char *close = strstr(xml, "</plist>");
	if (!*start || !close) return -1;
	*end = close;
	while (*end > *start && strncmp(*end, "</dict>", 7) != 0) (*end)--;
	return *end > *start ? 0 : -1;
}

static void xml_escape(struct buf *b, const char *s)
{
	for (; *s; s++) {
		if (*s == '&') puts_b(b, "&amp;");
		else if (*s == '<') puts_b(b, "&lt;");
		else if (*s == '>') puts_b(b, "&gt;");
		else put(b, s, 1);
	}
}

int main(int argc, char **argv)
{
	const char *id = NULL;
	int no_matching = 0, verbose = 0, i = 1;
	for (; i < argc && argv[i][0] == '-'; i++) {
		if (!strcmp(argv[i], "-b") && i + 1 < argc) id = argv[++i];
		else if (!strcmp(argv[i], "-n")) no_matching = 1;
		else if (!strcmp(argv[i], "-v")) verbose = 1;
		else die("%s", "usage: kextload [-nv] -b BUNDLE.ID KEXT_DIR...");
	}
	int nkexts = argc - i;
	if (!id || nkexts < 1 || nkexts > MAX_KEXTS) die("%s", "usage: kextload [-nv] -b BUNDLE.ID KEXT_DIR...");

	struct buf mk = {0}, pl = {0};
	uint8_t zero[MKEXT_HDR] = {0};
	put(&mk, zero, MKEXT_HDR);
	puts_b(&pl, "<dict><key>_MKEXTInfoDictionaries</key><array>");

	for (int k = 0; k < nkexts; k++) {
		const char *dir = argv[i + k];
		char path[1024], exec_rel[512] = "";
		size_t len;
		int contents = 1;
		snprintf(path, sizeof(path), "%s/Contents/Info.plist", dir);
		char *xml = read_file(path, &len);
		if (!xml) {
			contents = 0;
			snprintf(path, sizeof(path), "%s/Info.plist", dir);
			xml = read_file(path, &len);
		}
		if (!xml) die("no Info.plist in %s", dir);
		const char *ds, *de;
		if (top_dict(xml, &ds, &de) != 0) die("cannot parse %s", path);

		long exec_off = -1;
		char *exe = plist_string(xml, "CFBundleExecutable");
		if (exe && *exe) {
			snprintf(exec_rel, sizeof(exec_rel), contents ? "Contents/MacOS/%s" : "%s", exe);
			char epath[1024];
			snprintf(epath, sizeof(epath), "%s/%s", dir, exec_rel);
			size_t elen;
			char *ed = read_file(epath, &elen);
			if (!ed) die("cannot read %s", epath);
			pad(&mk, 8);
			exec_off = (long)mk.len;
			put_be32(&mk, 0);
			put_be32(&mk, (uint32_t)elen);
			put(&mk, ed, elen);
			free(ed);
		}
		/* The kext's own dictionary, with the _MKEXT keys added before its closing tag. */
		put(&pl, ds, (size_t)(de - ds));
		puts_b(&pl, "<key>_MKEXTBundlePath</key><string>");
		xml_escape(&pl, dir);
		puts_b(&pl, "</string>");
		if (exec_off >= 0) {
			char num[64];
			snprintf(num, sizeof(num), "<integer size=\"32\">0x%lx</integer>", exec_off);
			puts_b(&pl, "<key>_MKEXTExecutable</key>");
			puts_b(&pl, num);
			puts_b(&pl, "<key>_MKEXTExecutableRelativePath</key><string>");
			xml_escape(&pl, exec_rel);
			puts_b(&pl, "</string>");
		}
		puts_b(&pl, "</dict>");
		if (verbose) {
			printf("kextload: + %s%s\n", dir, exec_off >= 0 ? "" : " (no executable)");
		}
		free(exe);
		free(xml);
	}
	puts_b(&pl, "</array><key>Kext Request Predicate</key><string>Load</string>"
	    "<key>Kext Request Arguments</key><dict><key>CFBundleIdentifier</key><string>");
	xml_escape(&pl, id);
	puts_b(&pl, "</string><key>Start Exclude Level</key><integer size=\"32\">0x0</integer>"
	    "<key>Start Matching Exclude Level</key><integer size=\"32\">");
	puts_b(&pl, no_matching ? "0x2" : "0x0");
	puts_b(&pl, "</integer></dict></dict>");
	put(&pl, "", 1);                         /* NUL-terminated, as the kernel wants */

	pad(&mk, 4096);                          /* the plist on a page boundary */
	size_t plist_off = mk.len;
	put(&mk, pl.p, pl.len);
	be32(mk.p + 0, MKEXT_MAGIC);
	be32(mk.p + 4, MKEXT_SIGNATURE);
	be32(mk.p + 8, (uint32_t)mk.len);
	be32(mk.p + 16, MKEXT_VERSION_2);
	be32(mk.p + 20, (uint32_t)nkexts);
	be32(mk.p + 24, CPU_TYPE_ARM64);
	be32(mk.p + 28, CPU_SUBTYPE_ARM64_ALL);
	be32(mk.p + 32, (uint32_t)plist_off);
	be32(mk.p + 36, 0);
	be32(mk.p + 40, (uint32_t)pl.len);
	be32(mk.p + 12, adler32(mk.p + 16, mk.len - 16));
	printf("kextload: mkext %zu bytes (%d kexts, plist %zu bytes), loading %s\n", mk.len, nkexts, pl.len, id);

	vm_offset_t resp = 0, logd = 0;
	mach_msg_type_number_t resp_n = 0, log_n = 0;
	kern_return_t op = KERN_FAILURE;
	/* user_log_flags 0xffff: ask for the kernel's load messages in log_data. */
	kern_return_t kr = kext_request(mach_host_self(), 0xffffu, (vm_offset_t)mk.p, (mach_msg_type_number_t)mk.len,
	    &resp, &resp_n, &logd, &log_n, &op);
	if (logd && log_n && (verbose || kr != KERN_SUCCESS || op != 0)) {
		/* The log is a serialized OSArray (flags, then message strings): print the strings. */
		const char *p = (const char *)logd, *end = p + log_n;
		while ((p = strstr(p, "<string")) != NULL && p < end) {
			const char *s = strchr(p, '>');
			const char *e = s ? strstr(s, "</string>") : NULL;
			if (!e || e > end) break;
			printf("kernel: %.*s\n", (int)(e - s - 1), s + 1);
			p = e;
		}
	}
	if (kr != KERN_SUCCESS) {
		printf("kextload: kext_request failed: 0x%x\n", kr);
		return 1;
	}
	printf("kextload: %s: result 0x%x (%s)\n", id, op, op == 0 ? "loaded" : "FAILED");
	return op == 0 ? 0 : 1;
}
