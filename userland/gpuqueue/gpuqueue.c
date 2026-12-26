/* SPDX-License-Identifier: BSD-2-Clause
 * M14, G5: tests the GPU driver's job queue (xnu/graphics/PIEV3D.cpp) from a program: many jobs at once, waiting, jobs that
 * fail, buffers given back while they are in use, many and large buffers, programs that go away in the middle, threads, and
 * surfaces of XNU (IOSurface) as the GPU's memory, and the memory that the display reads (with kern.macflip=1; nothing of it
 * is shown).
 *   gpuqueue [dry]     dry: the driver runs with v3d=3, without a GPU, so there are no pixels to compare
 *   gpuqueue screens [dry]     only the part about the display's memory
 *   gpuqueue flip N    sets kern.macflip (for systems without sysctl) and prints kern.macflip_info
 *   gpuqueue kernel N  runs the driver's own test N (sysctl kern.v3dtest) and prints what it says (kern.v3d)
 * The exit status is the number of failed checks. */
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <dlfcn.h>
#include <errno.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <unistd.h>

enum { CREATE = 2, RELEASE = 3, SYNC = 7, IMPORT = 8, DISPLAY = 9, RENDER2 = 12, COPY2 = 13, WAIT = 14, QUERY = 15, DIRECT = 21, COMPUTE2 = 22, QUIET_RELEASE = 30 };
enum { W = 64, H = 4, PIECE = W * H * 4 };
struct copy2 { uint32_t icfg, iia, iis, ica, iua, ioa, ios, ioc, coef[4], flags, count, buffers[64]; };
struct render2 { uint32_t job[7], flags, count, buffers[64]; };
struct compute2 { uint32_t job[8], count, buffers[64]; };
struct buffer { uint64_t handle, address, size; uint32_t *at; };

static io_connect_t gpu;
static int dry, failed;

static uint64_t us(void)
{
	static mach_timebase_info_data_t t;
	if (!t.denom) mach_timebase_info(&t);
	return mach_absolute_time() * t.numer / t.denom / 1000;
}

static void check(int ok, const char *what, uint64_t a, uint64_t b)
{
	printf("%s: %s (0x%llx, 0x%llx)\n", ok ? "PASS" : "FAIL", what, a, b);
	failed += !ok;
}

static kern_return_t call(uint32_t n, uint64_t *in, uint32_t ins, uint64_t *out, uint32_t outs)
{
	return IOConnectCallScalarMethod(gpu, n, in, ins, out, out ? &outs : NULL);
}

static kern_return_t open_gpu(void)
{
	io_service_t s = IOServiceGetMatchingService(MACH_PORT_NULL, IOServiceMatching("PIEV3D"));
	return s ? IOServiceOpen(s, mach_task_self(), 0, &gpu) : kIOReturnNoDevice;
}

static kern_return_t make(struct buffer *b, uint32_t how, uint64_t size)
{
	uint64_t out[3];
	mach_vm_address_t at = 0;
	mach_vm_size_t mapped = 0;
	kern_return_t r = call(how, &size, 1, out, 3);
	if (r) return r;
	r = IOConnectMapMemory64(gpu, (uint32_t)out[0], mach_task_self(), &at, &mapped, kIOMapAnywhere);
	*b = (struct buffer){out[0], out[1], out[2], (uint32_t *)at};
	return r;
}

static kern_return_t drop(struct buffer *b)
{
	IOConnectUnmapMemory64(gpu, (uint32_t)b->handle, mach_task_self(), (mach_vm_address_t)b->at);
	return call(RELEASE, &b->handle, 1, NULL, 0);
}

static kern_return_t queue(uint32_t n, const void *job, size_t size, uint64_t *number)
{
	uint32_t outs = 1;
	kern_return_t r;
	do {
		outs = 1;
		r = IOConnectCallMethod(gpu, n, NULL, 0, job, size, number, &outs, NULL, NULL);
	} while (r == kIOReturnBusy && !usleep(200));
	return r;
}

/* Piece i of a, 64x4 pixels row by row, becomes 16 tiles of 4x4 pixels in b. */
static kern_return_t copy(struct buffer *a, struct buffer *b, uint32_t i, uint64_t *number)
{
	struct copy2 j = {.icfg = 4 << 9, .iia = (uint32_t)a->address + i * PIECE, .iis = W, .ioa = ((uint32_t)b->address + i * PIECE) | 3 << 3,
	    .ios = H << 16 | W, .count = 2, .buffers = {(uint32_t)a->handle | 1u << 31, (uint32_t)b->handle}};
	return queue(COPY2, &j, sizeof(j), number);
}

static uint32_t zeros;    /* of the wrong pixels: old zeros from the CPU's cache */

static uint32_t wrong(struct buffer *a, struct buffer *b, uint32_t pieces)
{
	uint32_t bad = 0;
	zeros = 0;
	call(SYNC, &b->handle, 1, NULL, 0);
	for (uint32_t i = 0; i < pieces && !dry; i++)
		for (uint32_t y = 0; y < H; y++)
			for (uint32_t x = 0; x < W; x++)
				if (b->at[i * PIECE / 4 + x / 4 * 16 + y * 4 + x % 4] != a->at[i * PIECE / 4 + y * W + x]) bad++, zeros += !b->at[i * PIECE / 4 + x / 4 * 16 + y * 4 + x % 4];
	return bad;
}

static void fill(struct buffer *a, uint32_t seed)
{
	for (uint32_t i = 0; i < a->size / 4; i++) a->at[i] = (i + seed) * 2654435761u;
	call(SYNC, &a->handle, 1, NULL, 0);
}

static kern_return_t wait_for(uint64_t number, uint64_t limit)
{
	uint64_t in[2] = {number, limit}, out[5];
	return call(WAIT, in, 2, out, 5);
}

static void *worker(void *arg)
{
	struct buffer a, b;
	uint64_t number = 0, bad = 0;
	if (make(&a, CREATE, 64 * PIECE) || make(&b, CREATE, 64 * PIECE)) return (void *)1000;
	fill(&a, (uint32_t)(uintptr_t)arg * 77777);
	for (int round = 0; round < 4; round++) {
		memset(b.at, 0, b.size);
		call(SYNC, &b.handle, 1, NULL, 0);
		for (uint32_t i = 0; i < 64; i++) bad += copy(&a, &b, i, &number) != 0;
		bad += wait_for(number, 9000000) != 0;
		bad += wrong(&a, &b, 64);
	}
	bad += drop(&a) != 0;
	bad += drop(&b) != 0;
	return (void *)(uintptr_t)bad;
}

/* A surface of XNU: the GPU copies into it, the program looks at it through IOSurface. */
static void surface(void)
{
	void *lib = dlopen("/System/Library/Frameworks/IOSurface.framework/IOSurface", RTLD_NOW);
	void *(*create)(CFDictionaryRef) = lib ? (void *(*)(CFDictionaryRef))dlsym(lib, "IOSurfaceCreate") : NULL;
	uint32_t (*get_id)(void *) = lib ? (uint32_t (*)(void *))dlsym(lib, "IOSurfaceGetID") : NULL;
	void *(*base)(void *) = lib ? (void *(*)(void *))dlsym(lib, "IOSurfaceGetBaseAddress") : NULL;
	if (!create || !get_id || !base || !IOServiceGetMatchingService(MACH_PORT_NULL, IOServiceMatching("IOSurfaceRoot"))) {
		printf("SKIP: surfaces, this system has no service for them\n");
		return;
	}
	const char *names[] = {"IOSurfaceWidth", "IOSurfaceHeight", "IOSurfaceBytesPerElement", "IOSurfaceBytesPerRow", "IOSurfacePixelFormat"};
	int values[] = {W, 64, 4, W * 4, 'BGRA'};
	CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	for (int i = 0; i < 5; i++)
		CFDictionarySetValue(d, CFStringCreateWithCString(NULL, names[i], kCFStringEncodingASCII), CFNumberCreate(NULL, kCFNumberIntType, &values[i]));
	void *s = create(d);
	struct buffer a, b;
	uint64_t number = 0;
	if (!s) {
		check(0, "make a surface", 0, 0);
		return;
	}
	kern_return_t r = make(&b, IMPORT, get_id(s)), r2 = make(&a, CREATE, 16 * PIECE);
	check(!r && !r2, "a surface as the GPU's memory", r, b.size);
	if (r || r2) return;
	fill(&a, 5);
	for (uint32_t i = 0; i < 16; i++) copy(&a, &b, i, &number);
	r = wait_for(number, 5000000);
	call(SYNC, &b.handle, 1, NULL, 0);
	struct buffer seen = b;
	seen.at = base(s);
	uint32_t bad = wrong(&a, &seen, 16);
	check(!r && !bad, "16 copies into it, looked at through IOSurface", r, bad);
	if (bad) printf("  of %u wrong pixels %u are 0\n", bad, zeros);
	check(!drop(&b), "give it back", 0, 0);
	uint64_t none = 0x7fffffff, out[3];
	r = call(IMPORT, &none, 1, out, 3);
	check(r == kIOReturnNotFound, "a surface that does not exist", r, 0);
	drop(&a);
}

/* The memory that the display reads: the GPU copies into a picture that is not on the screen, and it is given back undrawn. */
static void screens(void)
{
	enum { TAKE = 3, GIVE = 1, GIVE_UP = 2, WHICH = 4, SCREEN = 0xFB00, SURFACE = 0x7ffffff0 };
	uint64_t zero = 0, d[5] = {0}, out[4] = {0}, number = 0;
	kern_return_t r = call(DISPLAY, &zero, 1, d, 5);
	if (r) {
		printf("SKIP: the display's memory (0x%x), kern.macflip is not 1\n", r);
		return;
	}
	check(d[1] && d[2] && d[3] >= d[1] * 4 && d[4] == d[2] * d[3], "size of the display", d[1], d[2]);
	uint64_t which[3] = {WHICH, SURFACE, 0}, take[6] = {TAKE, SURFACE, d[1], d[2], d[3], 0};
	r = call(DIRECT, which, 3, out, 1);
	check(!r && !out[0], "which display", r, out[0]);
	take[4] = d[3] + 4;
	r = call(DIRECT, take, 6, out, 4);
	check(r == kIOReturnUnsupported, "a picture of the wrong size", r, 0);
	take[4] = d[3];
	for (int i = 0; i < 100 && (r = call(DIRECT, take, 6, out, 4)) == kIOReturnBusy; i++) usleep(20000);
	check(!r && (out[0] & 0xff) < 3 && out[1] && out[2] == d[4], "take a picture", r, out[0]);
	if (r) return;
	uint64_t index = out[0] & 0xff, give[5] = {GIVE_UP, SURFACE, index, 0, 0};
	struct buffer a, b = {out[3], out[1], out[2], NULL};
	mach_vm_address_t at = 0, beyond = 0;
	mach_vm_size_t mapped = 0;
	r = IOConnectMapMemory64(gpu, SCREEN + (uint32_t)index, mach_task_self(), &at, &mapped, kIOMapAnywhere);
	check(!r && mapped >= d[4], "the program sees it", r, mapped);
	kern_return_t r2 = make(&a, CREATE, 256 * PIECE);
	b.at = (uint32_t *)at;
	if (!r && !r2) {
		int bad = 0;
		fill(&a, 99);
		for (uint32_t i = 0; i < 256; i++) bad += copy(&a, &b, i, &number) != 0;
		r = wait_for(number, 5000000);
		uint32_t pixels = wrong(&a, &b, 256);
		check(!bad && !r && !pixels, "256 copies into it", r, pixels);
		drop(&a);
	}
	check(IOConnectMapMemory64(gpu, SCREEN + 3, mach_task_self(), &beyond, &mapped, kIOMapAnywhere) != 0, "a fourth picture", 0, 0);
	give[0] = GIVE;
	give[3] = number + 1000000;
	r = call(DIRECT, give, 5, NULL, 0);
	check(r == kIOReturnBadArgument, "drawn by a job that was never sent", r, 0);
	give[0] = GIVE_UP;
	give[3] = 0;
	r = call(DIRECT, give, 5, NULL, 0);
	check(!r, "give it back undrawn", r, 0);
	IOConnectUnmapMemory64(gpu, SCREEN + (uint32_t)index, mach_task_self(), at);
}

int main(int argc, char **argv)
{
	if (argc > 2 && !strcmp(argv[1], "kernel")) {
		static char text[8192];
		int which = atoi(argv[2]);
		size_t size = sizeof(text) - 1;
		int r = sysctlbyname("kern.v3dtest", NULL, NULL, &which, sizeof(which));
		sysctlbyname("kern.v3d", text, &size, NULL, 0);
		printf("%s\nkernel test %d: %s\n", text, which, r ? "FAIL" : "PASS");
		return r != 0;
	}
	if (argc > 2 && !strcmp(argv[1], "flip")) {
		static char text[8192];
		int mode = atoi(argv[2]), now = -1;
		size_t size = sizeof(text) - 1, ints = sizeof(now);
		int r = sysctlbyname("kern.macflip", &now, &ints, &mode, sizeof(mode));
		printf("kern.macflip: %d -> %d: %s\n", now, mode, r ? strerror(errno) : "PASS");
		if (!sysctlbyname("kern.macflip_info", text, &size, NULL, 0)) printf("%s\n", text);
		return r != 0;
	}
	const int only = argc > 1 && !strcmp(argv[1], "screens");
	dry = argc > 1 + only && !strcmp(argv[1 + only], "dry");
	kern_return_t r = open_gpu();
	check(!r, "open", r, 0);
	if (r) return failed;
	if (only) {
		screens();
		IOServiceClose(gpu);
		printf("gpuqueue: %s, %d failed\n", failed ? "FAIL" : "PASS", failed);
		return failed;
	}

	struct buffer a, b;
	uint64_t number = 0, first = 0, q[10] = {0};
	r = make(&a, CREATE, 1024 * PIECE);
	kern_return_t r2 = make(&b, CREATE, 1024 * PIECE);
	check(!r && !r2, "two buffers of 1 MB", r, r2);
	if (r || r2) return failed;
	fill(&a, 0);

	uint64_t begin = us();
	int bad = 0;
	for (uint32_t i = 0; i < 1024; i++) {
		bad += copy(&a, &b, i, &number) != 0;
		if (!i) first = number;
	}
	uint64_t sent = us() - begin;
	r = wait_for(number, 9000000);
	check(!bad && !r && number == first + 1023, "1024 copies", bad, r);
	printf("  sent in %llu us, done after %llu us\n", sent, us() - begin);
	uint32_t pixels = wrong(&a, &b, 1024);
	check(!pixels, "their pixels", pixels, 0);

	call(QUERY, NULL, 0, q, 6);
	check(q[0] == number && q[1] == number && !q[4], "the queue is empty again", q[0], q[1]);
	uint64_t failures = q[3];
	r = wait_for(number + 1, 0);
	check(r == kIOReturnBadArgument, "wait for a job that was never sent", r, 0);
	uint64_t none = 0;
	r = call(RELEASE, &none, 1, NULL, 0);
	check(r == kIOReturnNotFound, "give back buffer 0", r, 0);
	uint64_t part[3] = {b.handle, b.address + 8192, 4096}, beyond[3] = {b.handle, b.address + b.size - 64, 128};
	r = call(SYNC, part, 3, NULL, 0);
	r2 = call(SYNC, beyond, 3, NULL, 0);
	check(!r && r2, "a part of a buffer, and one that is too long", r, r2);

	struct copy2 j = {.icfg = 4 << 9, .iia = dry ? 0 : 0xe0000000, .iis = W, .ioa = dry ? 0 : (uint32_t)b.address | 3 << 3, .ios = H << 16 | W,
	    .count = 1, .buffers = {(uint32_t)b.handle}};
	uint64_t failing = 0, after = 0;
	r = queue(COPY2, &j, sizeof(j), &failing);
	r2 = copy(&a, &b, 0, &after);
	kern_return_t w1 = wait_for(failing, 5000000), w2 = wait_for(after, 5000000);
	check(!r && !r2 && w1 == kIOReturnIOError && !w2, "a job that fails, and the one behind it", w1, w2);
	uint32_t outs = 10;
	IOConnectCallScalarMethod(gpu, QUERY, &failing, 1, q, &outs);
	check(outs == 10 && q[2] == failing && q[3] == failures + 1 && (q[6] & 0xffff) == 15, "why it failed", q[6], q[7]);
	j.buffers[0] = 16000;
	r = queue(COPY2, &j, sizeof(j), &number);
	j.count = 65;
	r2 = queue(COPY2, &j, sizeof(j), &number);
	check(r == kIOReturnBadArgument && r2 == kIOReturnBadArgument, "a buffer that is not there, and too many", r, r2);
	r = queue(COPY2, &j, sizeof(j) - 4, &number);
	check(r == kIOReturnBadArgument, "a record of the wrong length", r, 0);

	if (dry) {
		struct render2 c = {.job = {16, 32, 48, 64}, .flags = 3, .count = 2, .buffers = {(uint32_t)a.handle | 1u << 31, (uint32_t)b.handle}};
		struct compute2 e = {.job = {1}, .count = 1, .buffers = {(uint32_t)a.handle}};
		r = queue(RENDER2, &c, sizeof(c), &number);
		r2 = queue(COMPUTE2, &e, sizeof(e), &after);
		w1 = wait_for(after, 5000000);
		check(!r && !r2 && !w1 && after == number + 1, "a picture and a program", r, w1);
	}

	/* Given back while 200 jobs still use it. */
	struct buffer c;
	r = make(&c, CREATE, 256 * PIECE);
	bad = 0;
	for (uint32_t i = 0; i < 200; i++) bad += copy(&a, &c, i, &number) != 0;
	call(QUERY, NULL, 0, q, 6);
	r2 = drop(&c);
	w1 = wait_for(number, 9000000);
	check(!r && !bad && !r2 && !w1, "a buffer given back with jobs waiting", q[4], w1);

	/* Taken back before its turn. */
	for (uint32_t i = 0; i < 200; i++) copy(&a, &b, i, &number);
	uint64_t in[3] = {number, 1, 1}, out[5];
	r = call(WAIT, in, 3, out, 5);
	w1 = wait_for(number, 9000000);
	check((r == kIOReturnAborted && w1 == kIOReturnAborted) || (!r && !w1), "a job taken back", r, w1);

	/* Many, twice: the numbers and the addresses must be free again. */
	static struct buffer many[3000];
	for (int round = 0; round < 2; round++) {
		begin = us();
		int n = 0;
		for (r = 0; n < 3000 && !(r = make(&many[n], CREATE, 16384)); n++) many[n].at[0] = (uint32_t)n;
		uint64_t made = us() - begin;
		bad = 0;
		for (int i = 0; i < n; i++) bad += many[i].at[0] != (uint32_t)i;
		for (int i = 0; i < n; i++) bad += drop(&many[(i * 7 + 3) % n]) != 0;
		check(n == 3000 && !bad, "3000 buffers", n, r);
		printf("  made in %llu us, all over after %llu us\n", made, us() - begin);
	}
	r = make(&c, CREATE, 200 << 20);
	if (!r) c.at[(200 << 20) / 4 - 1] = 7;
	check(!r && !drop(&c), "a buffer of 200 MB", r, 0);

	pthread_t t[4];
	void *result;
	begin = us();
	for (uintptr_t i = 0; i < 4; i++) pthread_create(&t[i], NULL, worker, (void *)(i + 1));
	uint64_t sum = 0;
	for (int i = 0; i < 4; i++) pthread_join(t[i], &result), sum += (uintptr_t)result;
	check(!sum, "four threads, 256 copies each", sum, us() - begin);

	/* Another program that ends without waiting or giving back anything. */
	call(QUERY, NULL, 0, q, 6);
	uint64_t before = q[1];
	fflush(stdout);
	pid_t child = fork();
	if (!child) {
		struct buffer x, y;
		if (open_gpu() || make(&x, CREATE, 256 * PIECE) || make(&y, CREATE, 256 * PIECE)) _exit(1);
		for (uint32_t i = 0; i < 250; i++) if (copy(&x, &y, i, &number)) _exit(2);
		_exit(0);
	}
	int status = 0;
	waitpid(child, &status, 0);
	call(QUERY, NULL, 0, q, 6);
	uint64_t waiting = q[4];
	r = wait_for(q[1], 9000000);
	r2 = copy(&a, &b, 0, &number) ? 1 : wait_for(number, 5000000);
	check(!status && q[1] > before && !r2, "a program that ends in the middle", status, r2);
	printf("  %llu jobs of %llu were waiting when it ended, the wait for the last one says 0x%x\n", waiting, q[1] - before, r);

	surface();
	screens();
	check(!drop(&a) && !drop(&b), "give back the rest", 0, 0);
	IOServiceClose(gpu);
	printf("gpuqueue: %s, %d failed\n", failed ? "FAIL" : "PASS", failed);
	return failed;
}
