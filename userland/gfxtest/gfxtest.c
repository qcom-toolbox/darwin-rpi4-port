/* SPDX-License-Identifier: BSD-2-Clause
 * M13: check IOSurfaceRoot and IOMobileFramebuffer (xnu/graphics/) through XNU's own frameworks.
 * gfxtest [seconds]: a red, green, blue and white quarter on the screen, with a half transparent square. */
typedef const void *CF;
typedef struct { double x, y, w, h; } Rect;
extern int printf(const char *, ...);
extern unsigned sleep(unsigned);
extern int atoi(const char *);
extern const char kCFTypeDictionaryKeyCallBacks, kCFTypeDictionaryValueCallBacks;
CF CFDictionaryCreateMutable(CF, long, CF, CF); void CFDictionarySetValue(CF, CF, CF);
CF CFNumberCreate(CF, long, const void *); void CFRelease(CF); CF CFStringCreateWithCString(CF, const char *, unsigned);
unsigned char CFEqual(CF, CF); unsigned char CFNumberGetValue(CF, long, void *);
CF IOSurfaceCreate(CF); int IOSurfaceLock(CF, unsigned, unsigned *); int IOSurfaceUnlock(CF, unsigned, unsigned *);
void *IOSurfaceGetBaseAddress(CF); unsigned long IOSurfaceGetBytesPerRow(CF), IOSurfaceGetWidth(CF), IOSurfaceGetHeight(CF), IOSurfaceGetAllocSize(CF);
unsigned IOSurfaceGetID(CF), IOSurfaceGetSeed(CF), IOSurfaceGetPixelFormat(CF);
void IOSurfaceSetValue(CF, CF, CF); CF IOSurfaceCopyValue(CF, CF); void IOSurfaceRemoveValue(CF, CF);
unsigned IOSurfaceCreateMachPort(CF); CF IOSurfaceLookupFromMachPort(unsigned);
void IOSurfaceIncrementUseCount(CF), IOSurfaceDecrementUseCount(CF); unsigned char IOSurfaceIsInUse(CF);
unsigned long IOSurfaceGetPlaneCount(CF), IOSurfaceGetBytesPerRowOfPlane(CF, unsigned long), IOSurfaceGetHeightOfPlane(CF, unsigned long);
void *IOSurfaceGetBaseAddressOfPlane(CF, unsigned long);
int IOMobileFramebufferGetMainDisplay(void **), IOMobileFramebufferGetDisplaySize(void *, double *), IOMobileFramebufferSwapBegin(void *, int *),
    IOMobileFramebufferSwapSetLayer(void *, int, CF, Rect, Rect, int), IOMobileFramebufferSwapEnd(void *);

static int bad;
static void check(const char *what, long ok) { printf("gfx: %-28s %s\n", what, ok ? "ok" : "WRONG"); bad += !ok; }
static CF str(const char *s) { return CFStringCreateWithCString(0, s, 0x08000100); }
static void set(CF d, const char *k, int v) { CF n = CFNumberCreate(0, 3, &v), s = str(k); CFDictionarySetValue(d, s, n); CFRelease(n); CFRelease(s); }
static CF surface(int w, int h)
{
	CF d = CFDictionaryCreateMutable(0, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	set(d, "IOSurfaceWidth", w); set(d, "IOSurfaceHeight", h); set(d, "IOSurfaceBytesPerElement", 4); set(d, "IOSurfacePixelFormat", 0x42475241);
	CF s = IOSurfaceCreate(d); CFRelease(d); return s;
}

int main(int argc, char **argv)
{
	CF s = surface(100, 50);
	check("IOSurfaceCreate", s != 0);
	if (!s) return 1;
	check("size", IOSurfaceGetWidth(s) == 100 && IOSurfaceGetHeight(s) == 50);
	check("bytes per row", IOSurfaceGetBytesPerRow(s) == 448);
	check("allocation", IOSurfaceGetAllocSize(s) >= 448 * 50);
	check("format", IOSurfaceGetPixelFormat(s) == 0x42475241);
	unsigned a = IOSurfaceGetSeed(s), *p = IOSurfaceGetBaseAddress(s);
	check("lock", !IOSurfaceLock(s, 0, 0)); p[5] = 0x12345678; check("unlock", !IOSurfaceUnlock(s, 0, 0));
	check("seed after writing", IOSurfaceGetSeed(s) == a + 1);
	IOSurfaceLock(s, 1, 0); IOSurfaceUnlock(s, 1, 0); check("seed after reading", IOSurfaceGetSeed(s) == a + 1);
	check("not in use", !IOSurfaceIsInUse(s)); IOSurfaceIncrementUseCount(s); check("in use", IOSurfaceIsInUse(s));
	IOSurfaceDecrementUseCount(s); check("not in use again", !IOSurfaceIsInUse(s));
	int v = 42, r = 0; CF n = CFNumberCreate(0, 3, &v), k = str("pie-test"), c;
	IOSurfaceSetValue(s, k, n); c = IOSurfaceCopyValue(s, k);
	check("value", c && CFNumberGetValue(c, 3, &r) && r == 42); IOSurfaceRemoveValue(s, k); check("value removed", !IOSurfaceCopyValue(s, k));
	unsigned port = IOSurfaceCreateMachPort(s); CF t = port ? IOSurfaceLookupFromMachPort(port) : 0;
	check("the same through a port", t && IOSurfaceGetID(t) == IOSurfaceGetID(s) && ((unsigned *)IOSurfaceGetBaseAddress(t))[5] == 0x12345678);

	void *fb = 0; double size[2] = {0, 0}; int id = 0;
	int e = IOMobileFramebufferGetMainDisplay(&fb); check("display", !e && fb);
	if (!fb) { printf("gfx: display: 0x%x\n", e); return 1; }
	IOMobileFramebufferGetDisplaySize(fb, size); int w = size[0], h = size[1]; printf("gfx: display %dx%d\n", w, h); check("display size", w > 0 && h > 0);
	if (w <= 0) return 1;
	CF big = surface(w, h), top = surface(200, 200);
	check("screen surfaces", big && top); if (!big || !top) return 1;
	unsigned row = IOSurfaceGetBytesPerRow(big) / 4, *q = IOSurfaceGetBaseAddress(big);
	for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) q[y * row + x] = y < h / 2 ? x < w / 2 ? 0xffff0000 : 0xff00ff00 : x < w / 2 ? 0xff0000ff : 0xffffffff;
	row = IOSurfaceGetBytesPerRow(top) / 4; q = IOSurfaceGetBaseAddress(top);
	for (int i = 0; i < 200; i++) for (int x = 0; x < 200; x++) q[i * row + x] = 0x80000000;
	check("frame begins", !IOMobileFramebufferSwapBegin(fb, &id));
	Rect f = {0, 0, w, h}, g = {0, 0, 200, 200}, m = {w / 2 - 100, h / 2 - 100, 200, 200};
	check("layer 0", !IOMobileFramebufferSwapSetLayer(fb, 0, big, f, f, 0)); check("layer 1", !IOMobileFramebufferSwapSetLayer(fb, 1, top, g, m, 0));
	check("frame ends", !IOMobileFramebufferSwapEnd(fb)); check("on screen: in use", IOSurfaceIsInUse(big));
	printf("gfx: %s-%d\n", bad ? "FAILED" : "PASSED", bad ? bad : 40 + 2);
	sleep(argc > 1 ? atoi(argv[1]) : 1);
	return bad != 0;
}
