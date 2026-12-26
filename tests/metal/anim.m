// SPDX-License-Identifier: BSD-2-Clause
// Animations that WindowServer computes itself, to measure its own speed and not that of a program. How many frames the
// screen got: sysctl kern.macframes=1 (or its counters), how much processor time: ps -o time. Not a test of its own.
//   anim small|big|glass|fade SECONDS [LEVEL]        in the session of the user at the screen
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void *obj;
typedef struct { double x, y, w, h; } rect;
static void (*send)(void);
static obj (*class)(const char *), (*S)(const char *);
#define SEND(type, ...) ((type (*)(obj, obj, ##__VA_ARGS__))send)
static obj get(obj o, const char *s) { return SEND(obj)(o, S(s)); }
static void yes(obj o, const char *s) { SEND(void, signed char)(o, S(s), 1); }
static void num(obj o, const char *s, long n) { SEND(void, long)(o, S(s), n); }
static void set(obj o, const char *s, obj v) { SEND(void, obj)(o, S(s), v); }
static void real(obj o, const char *s, double v) { SEND(void, double)(o, S(s), v); }
static obj text(const char *s) { return SEND(obj, const char *)(class("NSString"), S("stringWithUTF8String:"), s); }
static obj number(double v) { return SEND(obj, double)(class("NSNumber"), S("numberWithDouble:"), v); }

int main(int argc, char **argv) {
	const char *kind = argc > 1 ? argv[1] : "small";
	const int small = !strcmp(kind, "small"), fade = !strcmp(kind, "fade"), glass = !strcmp(kind, "glass");
	if (!dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_NOW) ||
	    !dlopen("/System/Library/Frameworks/QuartzCore.framework/QuartzCore", RTLD_NOW)) { puts(dlerror()); return 1; }
	send = (void (*)(void))dlsym(RTLD_DEFAULT, "objc_msgSend");
	class = (obj (*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
	S = (obj (*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
	num(get(class("NSApplication"), "sharedApplication"), "setActivationPolicy:", 1);
	const double w = small ? 640 : 1280, h = small ? 360 : 720, side = small ? 100 : fade ? 700 : 400;
	obj win = SEND(obj, rect, unsigned long, unsigned long, signed char)(get(class("NSWindow"), "alloc"),
	    S("initWithContentRect:styleMask:backing:defer:"), (rect){(1920 - w) / 2, (1080 - h) / 2, w, h}, 0, 2, 0);
	num(win, "setLevel:", argc > 3 ? atol(argv[3]) : 100);       // above the login screen: 3000
	obj view = get(win, "contentView");
	yes(view, "setWantsLayer:");
	if (glass) {                                                    // what is behind the window, blurred
		SEND(void, signed char)(win, S("setOpaque:"), 0);
		set(win, "setBackgroundColor:", get(class("NSColor"), "clearColor"));
		obj v = SEND(obj, rect)(get(class("NSVisualEffectView"), "alloc"), S("initWithFrame:"), (rect){0, 0, w, h});
		num(v, "setBlendingMode:", 0);
		num(v, "setState:", 1);
		set(view, "addSubview:", v);
	}
	obj l = get(class("CALayer"), "layer"), a;
	SEND(void, rect)(l, S("setFrame:"), (rect){10, 10, side, side});
	set(l, "setBackgroundColor:", get(get(class("NSColor"), "systemOrangeColor"), "CGColor"));
	real(l, "setCornerRadius:", 20);
	real(l, "setZPosition:", 10);
	set(get(view, "layer"), "addSublayer:", l);
	a = SEND(obj, obj)(class("CABasicAnimation"), S("animationWithKeyPath:"), text(fade ? "opacity" : "position.x"));
	set(a, "setFromValue:", number(fade ? 0 : side / 2 + 10));
	set(a, "setToValue:", number(fade ? 1 : w - side / 2 - 10));
	real(a, "setDuration:", 1);
	yes(a, "setAutoreverses:");
	SEND(void, float)(a, S("setRepeatCount:"), 1e6f);
	get(win, "orderFrontRegardless");
	SEND(void, obj, obj)(l, S("addAnimation:forKey:"), a, text("a"));
	set(get(class("NSRunLoop"), "currentRunLoop"), "runUntilDate:",
	    SEND(obj, double)(class("NSDate"), S("dateWithTimeIntervalSinceNow:"), argc > 2 ? atof(argv[2]) : 5));
	printf("%s done\n", kind);
	return 0;
}
