// SPDX-License-Identifier: BSD-2-Clause
// A cube that spins in a window. The six sides are layers in space; WindowServer turns and draws them, so with
// kern.macgpu=1 the Pi's GPU does. To look at, not a test: it runs until its window is closed.
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void *obj;
typedef struct { double x, y; } point;
typedef struct { double x, y, w, h; } rect;
typedef struct { double m[16]; } space;                                 // CATransform3D, row by row
static void (*send)(void);
static obj (*class)(const char *), (*S)(const char *);
#define SEND(type, ...) ((type (*)(obj, obj, ##__VA_ARGS__))send)
static obj get(obj o, const char *s) { return SEND(obj)(o, S(s)); }
static void flag(obj o, const char *s, int v) { SEND(void, signed char)(o, S(s), (signed char)v); }
static void num(obj o, const char *s, long n) { SEND(void, long)(o, S(s), n); }
static void set(obj o, const char *s, obj v) { SEND(void, obj)(o, S(s), v); }
static void real(obj o, const char *s, double v) { SEND(void, double)(o, S(s), v); }
static obj text(const char *s) { return SEND(obj, const char *)(class("NSString"), S("stringWithUTF8String:"), s); }
static obj number(double v) { return SEND(obj, double)(class("NSNumber"), S("numberWithDouble:"), v); }
static obj color(const char *s) { return get(get(class("NSColor"), s), "CGColor"); }

static signed char lastWindowClosed(obj self, obj what, obj app) { return 1; }

// A side of the cube: turned about the x or the y axis, then moved outwards.
static space side(double angle, int aboutX, double out) {
	const double c = cos(angle), s = sin(angle);
	return aboutX ? (space){{1, 0, 0, 0, 0, c, s, 0, 0, -s, c, 0, 0, -s * out, c * out, 1}}
	              : (space){{c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, s * out, 0, c * out, 1}};
}

static void spin(obj layer, const char *path, double seconds) {
	obj a = SEND(obj, obj)(class("CABasicAnimation"), S("animationWithKeyPath:"), text(path));
	set(a, "setFromValue:", number(0));
	set(a, "setToValue:", number(2 * M_PI));
	real(a, "setDuration:", seconds);
	SEND(void, float)(a, S("setRepeatCount:"), HUGE_VALF);
	flag(a, "setRemovedOnCompletion:", 0);
	set(a, "setTimingFunction:", SEND(obj, obj)(class("CAMediaTimingFunction"), S("functionWithName:"), text("linear")));
	SEND(void, obj, obj)(layer, S("addAnimation:forKey:"), a, text("spin"));
}

int main(void) {
	const double w = 640, h = 560, edge = 240;
	if (!dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_NOW) ||
	    !dlopen("/System/Library/Frameworks/QuartzCore.framework/QuartzCore", RTLD_NOW)) { puts(dlerror()); return 1; }
	send = (void (*)(void))dlsym(RTLD_DEFAULT, "objc_msgSend");
	class = (obj (*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
	S = (obj (*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
	obj (*newClass)(obj, const char *, size_t) = (obj (*)(obj, const char *, size_t))dlsym(RTLD_DEFAULT, "objc_allocateClassPair");
	void (*ready)(obj) = (void (*)(obj))dlsym(RTLD_DEFAULT, "objc_registerClassPair");
	signed char (*method)(obj, obj, void *, const char *) =
	    (signed char (*)(obj, obj, void *, const char *))dlsym(RTLD_DEFAULT, "class_addMethod");

	obj app = get(class("NSApplication"), "sharedApplication"), kind = newClass(class("NSObject"), "CubeDelegate", 0);
	method(kind, S("applicationShouldTerminateAfterLastWindowClosed:"), (void *)lastWindowClosed, "c@:@");
	ready(kind);
	set(app, "setDelegate:", get(kind, "new"));
	num(app, "setActivationPolicy:", 0);
	obj bar = get(class("NSMenu"), "new"), item = get(class("NSMenuItem"), "new"), menu = get(class("NSMenu"), "new");
	SEND(obj, obj, obj, obj)(menu, S("addItemWithTitle:action:keyEquivalent:"), text("Quit Cube"), S("terminate:"), text("q"));
	set(item, "setSubmenu:", menu);
	set(bar, "addItem:", item);
	set(app, "setMainMenu:", bar);

	obj win = SEND(obj, rect, unsigned long, unsigned long, signed char)(get(class("NSWindow"), "alloc"),
	    S("initWithContentRect:styleMask:backing:defer:"), (rect){0, 0, w, h}, 1 | 2 | 4 | 8, 2, 0);
	set(win, "setTitle:", text("Cube"));
	get(win, "center");
	obj view = get(win, "contentView");
	flag(view, "setWantsLayer:", 1);

	obj stage = get(class("CALayer"), "layer");                     // the view's own layer has its origin in a corner
	SEND(void, rect)(stage, S("setFrame:"), (rect){0, 0, w, h});
	num(stage, "setAutoresizingMask:", 2 | 16);
	set(stage, "setBackgroundColor:", color("blackColor"));
	SEND(void, space)(stage, S("setSublayerTransform:"), (space){{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -1.0 / 1100, 0, 0, 0, 1}});
	set(get(view, "layer"), "addSublayer:", stage);
	obj tumble = get(class("CATransformLayer"), "layer"), cube = get(class("CATransformLayer"), "layer");
	SEND(void, rect)(tumble, S("setFrame:"), (rect){(w - edge) / 2, (h - edge) / 2, edge, edge});
	num(tumble, "setAutoresizingMask:", 1 | 4 | 8 | 32);
	SEND(void, rect)(cube, S("setFrame:"), (rect){0, 0, edge, edge});
	set(stage, "addSublayer:", tumble);
	set(tumble, "addSublayer:", cube);

	static const char *const names[] = {"Claude", "Pi 4", "XNU", "V3D 4.2", "Darwin", "Pi(e)"};
	static const char *const colors[] = {"systemOrangeColor", "systemPinkColor", "systemPurpleColor", "systemBlueColor",
	                                     "systemGreenColor", "systemRedColor"};
	for (int i = 0; i < 6; i++) {
		obj l = get(class("CALayer"), "layer"), t = get(class("CATextLayer"), "layer");
		SEND(void, rect)(l, S("setFrame:"), (rect){0, 0, edge, edge});
		set(l, "setBackgroundColor:", color(colors[i]));
		set(l, "setBorderColor:", color("whiteColor"));
		real(l, "setBorderWidth:", 4);
		flag(l, "setDoubleSided:", 0);
		SEND(void, rect)(t, S("setFrame:"), (rect){0, edge / 2 - 32, edge, 64});
		set(t, "setString:", text(names[i]));
		real(t, "setFontSize:", 48);
		set(t, "setAlignmentMode:", text("center"));
		set(t, "setForegroundColor:", color("whiteColor"));
		set(l, "addSublayer:", t);
		SEND(void, space)(l, S("setTransform:"), i < 4 ? side(i * M_PI / 2, 0, edge / 2) : side(i == 4 ? M_PI / 2 : -M_PI / 2, 1, edge / 2));
		set(cube, "addSublayer:", l);
	}
	spin(cube, "transform.rotation.y", 8);
	spin(tumble, "transform.rotation.x", 13);

	set(win, "makeKeyAndOrderFront:", NULL);
	flag(app, "activateIgnoringOtherApps:", 1);
	get(app, "run");
	return 0;
}
