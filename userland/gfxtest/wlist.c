// SPDX-License-Identifier: BSD-2-Clause
// M13: list the windows WindowServer has: number, owner, layer, alpha, on screen, bounds.   wlist [-a]
// Everything is looked up at run time, so the program needs no XNU headers or stand-in libraries.
#include <dlfcn.h>
#include <stdio.h>
#include <stdint.h>

typedef const void *CF;
typedef struct { double x, y, w, h; } Rect;
#define CG "/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics"
#define FN(lib, ret, name, ...) ret (*name)(__VA_ARGS__) = (ret (*)(__VA_ARGS__))dlsym(lib, #name)

int
main(int argc, char **argv)
{
	void *cg = dlopen(CG, RTLD_NOW);
	if (!cg) {
		printf("%s\n", dlerror());
		return 1;
	}
	FN(cg, CF, CGWindowListCopyWindowInfo, uint32_t, uint32_t);
	FN(cg, _Bool, CGRectMakeWithDictionaryRepresentation, CF, Rect *);
	FN(cg, CF, CFArrayGetValueAtIndex, CF, long);
	FN(cg, long, CFArrayGetCount, CF);
	FN(cg, CF, CFDictionaryGetValue, CF, CF);
	FN(cg, _Bool, CFNumberGetValue, CF, long, void *);
	FN(cg, _Bool, CFStringGetCString, CF, char *, long, uint32_t);
	FN(cg, _Bool, CFBooleanGetValue, CF);
	CF list = CGWindowListCopyWindowInfo(argc > 1 ? 0 : 1, 0);      // 0: all windows, 1: on screen
	if (!list) {
		printf("no window list\n");
		return 1;
	}
	static const char *keys[] = { "kCGWindowNumber", "kCGWindowOwnerPID", "kCGWindowLayer", "kCGWindowSharingState" };
	for (long i = 0; i < CFArrayGetCount(list); i++) {
		CF w = CFArrayGetValueAtIndex(list, i), v;
		int n[4] = { 0 };
		double alpha = 0;
		char owner[80] = "?", title[80] = "";
		Rect r = { 0 };
		for (int k = 0; k < 4; k++) {
			if ((v = CFDictionaryGetValue(w, *(CF *)dlsym(cg, keys[k])))) {
				CFNumberGetValue(v, 9, &n[k]);          // kCFNumberIntType
			}
		}
		if ((v = CFDictionaryGetValue(w, *(CF *)dlsym(cg, "kCGWindowAlpha")))) {
			CFNumberGetValue(v, 13, &alpha);                // kCFNumberDoubleType
		}
		if ((v = CFDictionaryGetValue(w, *(CF *)dlsym(cg, "kCGWindowOwnerName")))) {
			CFStringGetCString(v, owner, sizeof(owner), 0x08000100);
		}
		if ((v = CFDictionaryGetValue(w, *(CF *)dlsym(cg, "kCGWindowName")))) {
			CFStringGetCString(v, title, sizeof(title), 0x08000100);
		}
		if ((v = CFDictionaryGetValue(w, *(CF *)dlsym(cg, "kCGWindowBounds")))) {
			CGRectMakeWithDictionaryRepresentation(v, &r);
		}
		v = CFDictionaryGetValue(w, *(CF *)dlsym(cg, "kCGWindowIsOnscreen"));
		printf("%5d %-20s pid %-5d layer %-11d alpha %.2f %s %4.0f,%-4.0f %4.0fx%-4.0f %s\n", n[0], owner, n[1], n[2], alpha,
		    v && CFBooleanGetValue(v) ? "on " : "off", r.x, r.y, r.w, r.h, title);
	}
	return 0;
}
