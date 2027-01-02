// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2027 The darwin-rpi4-port authors
//
// A Wi-Fi menu for the menu bar: the networks in reach, the one in use, and joining with a password. The system's own menu
// asks Apple's Wi-Fi driver family, which the Pi's driver does not use; this one asks pie-wifi-helper.
// Written without Objective-C syntax, as our other programs with windows: the SDK has no AppKit.
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

typedef void *obj;
typedef struct { double x, y, w, h; } rect;
static void (*message)(void);
static obj (*class)(const char *), (*S)(const char *);
#define SEND(type, ...) ((type (*)(obj, obj, ##__VA_ARGS__))message)
static obj get(obj o, const char *s) { return SEND(obj)(o, S(s)); }
static void flag(obj o, const char *s, int v) { SEND(void, signed char)(o, S(s), (signed char)v); }
static void num(obj o, const char *s, long n) { SEND(void, long)(o, S(s), n); }
static void set(obj o, const char *s, obj v) { SEND(void, obj)(o, S(s), v); }
static obj text(const char *s) { obj t = SEND(obj, const char *)(class("NSString"), S("stringWithUTF8String:"), s); return t ? t : SEND(obj, const char *)(class("NSString"), S("stringWithUTF8String:"), "?"); }
static const char *chars(obj o) { const char *c = o ? SEND(const char *)(o, S("UTF8String")) : NULL; return c ? c : ""; }

enum { Most = 40 };
typedef struct { char raw[132], name[36]; int strength, kind; } net;       // kind: 0 open, 1 password, 2 not possible here
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static net nets[Most]; static int count, working, up, there = 1;
static char current[132], problem[200], note[200], request[400];        // under lock; request: what the worker should do next
static obj me, item, menu;

// To the helper and back. The answer without its first line; *status is that line.
static char *ask(const char *what, int *status)
{
	struct sockaddr_un a = {.sun_family = AF_UNIX}; char *all = NULL; size_t n = 0;
	strlcpy(a.sun_path, "/var/run/pie-wifi.sock", sizeof(a.sun_path)); *status = -1;
	int s = socket(AF_UNIX, SOCK_STREAM, 0);
	if (s < 0 || connect(s, (struct sockaddr *)&a, sizeof(a))) { if (s >= 0) { close(s); } return NULL; }
	(void)write(s, what, strlen(what)); shutdown(s, SHUT_WR);
	all = calloc(1, 20000);
	for (ssize_t r; all && n < 19999 && (r = read(s, all + n, 19999 - n)) > 0;) { n += (size_t)r; }
	close(s);
	char *line = all ? strchr(all, '\n') : NULL;
	if (!line) { free(all); return NULL; }
	*status = atoi(all); memmove(all, line + 1, strlen(line + 1) + 1);
	return all;
}

static void readable(const char *raw, char *to, size_t room)
{
	size_t n = 0; unsigned v;
	while (*raw && n + 1 < room) { if (sscanf(raw, "\\x%2x", &v) == 1 && strlen(raw) >= 4) { to[n++] = (char)v; raw += 4; } else { to[n++] = *raw++; } }
	to[n] = 0;
}

static void show(void) { SEND(void, obj, obj, signed char)(me, S("performSelectorOnMainThread:withObject:waitUntilDone:"), S("rebuild:"), NULL, 0); }

static int field(const char *all, const char *key, char *to, size_t room)
{
	const size_t k = strlen(key); *to = 0;
	for (const char *l = all; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
		if (!strncmp(l, key, k) && l[k] == '\t') { strlcpy(to, l + k + 1, room); to[strcspn(to, "\r\n")] = 0; return 1; }
	}
	return 0;
}

static void look(void)
{
	int status; char link[8] = "", ssid[132] = "", bad[200] = ""; char *a = ask("status\n", &status);
	if (a && !status) { field(a, "link", link, sizeof(link)); field(a, "ssid", ssid, sizeof(ssid)); field(a, "problem", bad, sizeof(bad)); }
	pthread_mutex_lock(&lock);
	there = a && !status; up = !strcmp(link, "up"); strcpy(current, ssid); strcpy(problem, bad);
	pthread_mutex_unlock(&lock);
	free(a);
}

static void search(void)
{
	int status, n = 0; static net found[Most]; char *a = ask("scan\n", &status), *rest = a, *l;
	while (a && !status && (l = strsep(&rest, "\n"))) {
		char *f[5] = {0}, *r = l; for (int i = 0; i < 5 && r; i++) { f[i] = strsep(&r, i < 4 ? "\t" : "\r\n"); }
		if (!f[4] || !*f[4]) { continue; }
		int k = 0, strength = atoi(f[2]); while (k < n && strcmp(found[k].raw, f[4])) { k++; }
		if (k == Most) { continue; }
		if (k == n) { memset(&found[k], 0, sizeof(net)); strlcpy(found[k].raw, f[4], sizeof(found[k].raw)); readable(f[4], found[k].name, sizeof(found[k].name)); found[k].strength = -200; n++; }
		if (strength > found[k].strength) { found[k].strength = strength; found[k].kind = !strcmp(f[3], "open") ? 0 : !strcmp(f[3], "wpa2-psk") ? 1 : 2; }
	}
	for (int i = 1; i < n; i++) { net t = found[i]; int k = i; for (; k && found[k - 1].strength < t.strength; k--) { found[k] = found[k - 1]; } found[k] = t; }
	pthread_mutex_lock(&lock);
	if (a && !status) { memcpy(nets, found, sizeof(nets)); count = n; }
	pthread_mutex_unlock(&lock);
	free(a);
}

static void *worker(void *unused)
{
	(void)unused;
	for (;;) {
		char todo[400]; struct timespec until;
		pthread_mutex_lock(&lock);
		if (!*request) { clock_gettime(CLOCK_REALTIME, &until); until.tv_sec += 20; pthread_cond_timedwait(&wake, &lock, &until); }
		strcpy(todo, request); memset(request, 0, sizeof(request)); working = *todo != 0;
		pthread_mutex_unlock(&lock);
		if (*todo) { show(); }
		if (!strncmp(todo, "join\n", 5)) {
			int status, ok = 0; char *a = ask(todo, &status), want[132]; strlcpy(want, todo + 5, sizeof(want)); want[strcspn(want, "\n")] = 0;
			memset(todo, 0, sizeof(todo));
			for (int i = 0; !status && i < 25 && !ok; i++) { sleep(1); look(); pthread_mutex_lock(&lock); ok = up && !strcmp(current, want); int bad = *problem && i > 4; pthread_mutex_unlock(&lock); if (bad) { break; } }
			pthread_mutex_lock(&lock);
			if (ok) { *note = 0; } else if (status) { strlcpy(note, a && *a ? a : "The network was not stored.", sizeof(note)); note[strcspn(note, "\r\n")] = 0; }
			else { strlcpy(note, *problem ? problem : "The network did not answer.", sizeof(note)); }
			pthread_mutex_unlock(&lock);
			free(a);
		} else if (*todo) { search(); }
		look();
		pthread_mutex_lock(&lock); working = 0; pthread_mutex_unlock(&lock);
		show();
	}
	return NULL;
}

static obj add(const char *title, const char *action, int tag)
{
	obj i = SEND(obj, obj, obj, obj)(menu, S("addItemWithTitle:action:keyEquivalent:"), text(title), action ? S(action) : NULL, text(""));
	if (action) { set(i, "setTarget:", me); num(i, "setTag:", tag); } else { flag(i, "setEnabled:", 0); }
	return i;
}

static obj symbol(const char *name, const char *meaning)
{
	obj i = SEND(obj, obj, obj)(class("NSImage"), S("imageWithSystemSymbolName:accessibilityDescription:"), text(name), text(meaning));
	if (i) { flag(i, "setTemplate:", 1); }
	return i;
}

static void rebuild(obj self, obj cmd, obj unused)
{
	(void)self; (void)cmd; (void)unused; char now[36], line[260];
	pthread_mutex_lock(&lock);
	get(menu, "removeAllItems");
	readable(current, now, sizeof(now));
	obj picture = symbol(there && up ? "wifi" : there ? "wifi.exclamationmark" : "wifi.slash", "Wi-Fi"), button = get(item, "button");
	if (picture) { set(button, "setImage:", picture); } else { set(button, "setTitle:", text("Wi-Fi")); }
	if (!there) { add("The Wi-Fi driver is not running", NULL, 0); }
	else if (up && *now) { snprintf(line, sizeof(line), "Connected to %s", now); add(line, NULL, 0); }
	else { add(working ? "Working…" : "Not connected", NULL, 0); }
	if (*note) { add(note, NULL, 0); }
	set(menu, "addItem:", get(class("NSMenuItem"), "separatorItem"));
	for (int i = 0; i < count; i++) {
		const int s = nets[i].strength;
		snprintf(line, sizeof(line), "%s%s", nets[i].name, nets[i].kind == 2 ? " (not supported)" : "");
		obj e = add(line, nets[i].kind == 2 ? NULL : "choose:", i);
		obj p = symbol(nets[i].kind ? "lock.fill" : "lock.open", nets[i].kind ? "needs a password" : "open");
		if (p) { set(e, "setImage:", p); }
		if (up && !strcmp(nets[i].raw, current)) { num(e, "setState:", 1); }
		snprintf(line, sizeof(line), "%d dBm, %s", s, s > -60 ? "strong" : s > -75 ? "medium" : "weak"); set(e, "setToolTip:", text(line));
	}
	if (!count) { add(working ? "Searching…" : "No networks found", NULL, 0); }
	set(menu, "addItem:", get(class("NSMenuItem"), "separatorItem"));
	add("Search Again", "again:", 0);
	pthread_mutex_unlock(&lock);
}

static void order(const char *what)
{
	pthread_mutex_lock(&lock); strlcpy(request, what, sizeof(request)); *note = 0; pthread_cond_signal(&wake); pthread_mutex_unlock(&lock);
}

static void again(obj self, obj cmd, obj from) { (void)self; (void)cmd; (void)from; order("scan\n"); }

static void choose(obj self, obj cmd, obj from)
{
	(void)self; (void)cmd; net n; char line[400]; const long i = SEND(long)(from, S("tag"));
	pthread_mutex_lock(&lock); const int ok = i >= 0 && i < count; if (ok) { n = nets[i]; } pthread_mutex_unlock(&lock);
	if (!ok) { return; }
	if (!n.kind) { snprintf(line, sizeof(line), "join\n%s\n\n", n.raw); order(line); return; }
	obj alert = get(class("NSAlert"), "new"), secret = SEND(obj, rect)(get(class("NSSecureTextField"), "alloc"), S("initWithFrame:"), (rect){0, 0, 260, 24});
	snprintf(line, sizeof(line), "The Wi-Fi network “%s” needs a password.", n.name);
	set(alert, "setMessageText:", text(line)); set(alert, "setInformativeText:", text("It is stored on this Pi, and the network is joined at every start."));
	SEND(obj, obj)(alert, S("addButtonWithTitle:"), text("Join")); SEND(obj, obj)(alert, S("addButtonWithTitle:"), text("Cancel"));
	set(alert, "setAccessoryView:", secret); set(get(alert, "window"), "setInitialFirstResponder:", secret);
	flag(get(class("NSApplication"), "sharedApplication"), "activateIgnoringOtherApps:", 1);
	if (SEND(long)(alert, S("runModal")) == 1000) {
		const char *p = chars(get(secret, "stringValue"));
		if (strlen(p) < 8 || strlen(p) > 63) { pthread_mutex_lock(&lock); strcpy(note, "A password has 8 to 63 characters."); pthread_mutex_unlock(&lock); show(); }
		else { snprintf(line, sizeof(line), "join\n%s\n%s\n", n.raw, p); order(line); }
		memset(line, 0, sizeof(line));
	}
	set(secret, "setStringValue:", text("")); get(alert, "release"); get(secret, "release");
}

int main(void)
{
	if (!dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_NOW)) { puts(dlerror()); return 1; }
	message = (void (*)(void))dlsym(RTLD_DEFAULT, "objc_msgSend");
	class = (obj (*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
	S = (obj (*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
	obj (*newClass)(obj, const char *, size_t) = (obj (*)(obj, const char *, size_t))dlsym(RTLD_DEFAULT, "objc_allocateClassPair");
	void (*ready)(obj) = (void (*)(obj))dlsym(RTLD_DEFAULT, "objc_registerClassPair");
	signed char (*method)(obj, obj, void *, const char *) = (signed char (*)(obj, obj, void *, const char *))dlsym(RTLD_DEFAULT, "class_addMethod");
	get(class("NSAutoreleasePool"), "new");
	obj app = get(class("NSApplication"), "sharedApplication"), kind = newClass(class("NSObject"), "PIEWiFiMenu", 0);
	method(kind, S("rebuild:"), (void *)rebuild, "v@:@"); method(kind, S("choose:"), (void *)choose, "v@:@"); method(kind, S("again:"), (void *)again, "v@:@");
	ready(kind); me = get(kind, "new");
	num(app, "setActivationPolicy:", 1);                            // no icon in the Dock
	item = get(SEND(obj, double)(get(class("NSStatusBar"), "systemStatusBar"), S("statusItemWithLength:"), -2), "retain");
	menu = get(class("NSMenu"), "new"); flag(menu, "setAutoenablesItems:", 0); set(item, "setMenu:", menu);
	rebuild(me, NULL, NULL);
	pthread_t t; pthread_create(&t, NULL, worker, NULL); order("scan\n");
	get(app, "run");
	return 0;
}
