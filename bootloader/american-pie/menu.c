/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * American Pi(e): the menu for a bundle with more than one system. The
 * systems share the bundle's kernels and differ in their boot-args (the
 * root partition above all). mkbundle.py writes the table, an entry named
 * "systems", as lines of text:
 *
 *   timeout SECONDS
 *   default NAME
 *   system<TAB>NAME<TAB>TITLE<TAB>BOOT-ARGS
 *
 * The keys come from a USB keyboard (usbkbd.c) or the serial console: a number
 * starts that system, the arrows (or j and k) move, Enter starts. Everything
 * else is ignored, so that noise on an open line does nothing, and the
 * countdown never stops for good: a machine nobody looks at always boots.
 */

#include "menu.h"
#ifndef MENU_HOST_TEST
#include "fallback.h"
#include "fbcon.h"
#include "lib.h"
#include "uart.h"
#include "usbkbd.h"
#include "version.h"
#else
#include <string.h>
#endif

/* --- the table --------------------------------------------------------------- */

static bool
printable(const char *s, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		if (s[i] < 32 || s[i] > 126) {
			return false;
		}
	}
	return true;
}

/* A field of a line, up to a tab: copied, if it is printable text that fits. */
static bool
field(const char **p, const char *end, char *out, size_t outlen)
{
	const char *start = *p;
	while (*p < end && **p != '\t') {
		(*p)++;
	}
	size_t len = (size_t)(*p - start);
	if (*p == end || len == 0 || len >= outlen || !printable(start, len)) {
		return false;
	}
	memcpy(out, start, len);
	out[len] = '\0';
	(*p)++;                         /* the tab */
	return true;
}

static bool
starts(const char **p, const char *end, const char *word)
{
	size_t len = strlen(word);
	if ((size_t)(end - *p) < len || memcmp(*p, word, len)) {
		return false;
	}
	*p += len;
	return true;
}

static bool
parse_line(const char *p, const char *end, struct menu_table *t, char *want, bool *timeout)
{
	if (starts(&p, end, "timeout ")) {
		uint32_t v = 0;
		if (p == end || *timeout) {
			return false;
		}
		for (; p < end; p++) {
			if (*p < '0' || *p > '9' || (v = v * 10 + (uint32_t)(*p - '0')) > MENU_SECONDS_MAX) {
				return false;
			}
		}
		t->seconds = v;
		*timeout = true;
		return true;
	}
	if (starts(&p, end, "default ")) {
		size_t len = (size_t)(end - p);
		if (want[0] || len == 0 || len >= MENU_NAME_MAX || !printable(p, len)) {
			return false;
		}
		memcpy(want, p, len);
		want[len] = '\0';
		return true;
	}
	if (starts(&p, end, "system\t") && t->count < MENU_SYSTEMS_MAX) {
		struct menu_system *s = &t->systems[t->count];
		if (!field(&p, end, s->name, sizeof(s->name)) || !field(&p, end, s->title, sizeof(s->title)) ||
		    menu_find(t, s->name) != t->count || !printable(p, (size_t)(end - p))) {
			return false;
		}
		s->args = p;
		s->args_len = (size_t)(end - p);
		t->count++;
		return true;
	}
	return false;
}

bool
menu_parse(const char *text, size_t len, struct menu_table *t)
{
	char want[MENU_NAME_MAX] = "";
	bool timeout = false, good = true;

	memset(t, 0, sizeof(*t));
	const char *p = text, *end = text + len;
	while (good && p < end && *p) {
		const char *eol = p;
		while (eol < end && *eol && *eol != '\n') {
			eol++;
		}
		good = eol < end && *eol == '\n' && parse_line(p, eol, t, want, &timeout);
		p = eol + 1;
	}
	if (good && t->count > 0 && timeout && (t->chosen = menu_find(t, want)) < t->count) {
		return true;
	}
	memset(t, 0, sizeof(*t));
	return false;
}

unsigned
menu_find(const struct menu_table *t, const char *name)
{
	unsigned i = 0;
	while (i < t->count && strcmp(t->systems[i].name, name)) {
		i++;
	}
	return i;
}

/* --- the keys ---------------------------------------------------------------- */

static enum menu_action
move(struct menu_table *t, bool down)
{
	t->chosen = (t->chosen + (down ? 1 : t->count - 1)) % t->count;
	return MENU_MOVED;
}

enum menu_action
menu_key(struct menu_table *t, struct menu_keys *k, uint8_t c)
{
	/* Arrows are ESC [ A and ESC [ B, or with O; modifiers put numbers in between, which are no choice. */
	if (k->escape == 2) {
		if (c >= 0x20 && c < 0x40) {
			return MENU_NOTHING;
		}
		k->escape = 0;
		return c == 'A' ? move(t, false) : c == 'B' ? move(t, true) : MENU_NOTHING;
	}
	if (k->escape == 1 && (c == '[' || c == 'O')) {
		k->escape = 2;
		return MENU_NOTHING;
	}
	k->escape = c == 0x1b;
	if (c == '\r' || c == '\n') {
		return MENU_START;
	}
	if (c >= '1' && c < '1' + t->count) {
		t->chosen = c - '1';
		return MENU_START;
	}
	return c == 'k' ? move(t, false) : c == 'j' ? move(t, true) : MENU_NOTHING;
}

/* --- showing it -------------------------------------------------------------- */

#ifndef MENU_HOST_TEST
/* The line that changes goes to the serial port alone: in the log it would only be repetition. */
static void
serial_status(const struct menu_table *t, uint64_t left, bool last)
{
	char line[96];
	snprintf(line, sizeof(line), "\r> %u  %s, in %lu s    %s", t->chosen + 1, t->systems[t->chosen].title, left,
	    last ? "\r\n" : "");
	for (const char *p = line; *p; p++) {
		uart_putc_raw(*p);
	}
}

static void
screen(const struct menu_table *t, uint64_t left)
{
	size_t width = 0;
	char line[96];

	for (unsigned i = 0; i < t->count; i++) {
		width = MAX(width, strlen(t->systems[i].title));
	}
	for (unsigned i = 0; i < t->count; i++) {
		size_t n = (size_t)snprintf(line, sizeof(line), "  %u  %s", i + 1, t->systems[i].title);
		while (n < width + 7) {
			line[n++] = ' ';
		}
		line[n] = '\0';
		fbcon_menu_line(i, line, i == t->chosen);
	}
	snprintf(line, sizeof(line), "   starts in %lu s   ", left);
	fbcon_menu_line(t->count + 1, line, false);
}

/* Below the systems: which keys there are. */
static void
hint(const struct menu_table *t, bool usb)
{
	unsigned n = usbkbd_count();
	fbcon_menu_line(t->count + 2, !usb ? "Keys: serial console, number or arrows and Enter" :
	    n ? "Keys: a number, or arrows and Enter             " : "Looking for a USB keyboard ...                  ", false);
}

void
menu_run(struct menu_table *t, bool usb)
{
	uint64_t hz = read_cntfrq();
	if (t->count < 2 || t->seconds == 0 || hz == 0) {
		return;
	}
	bool on_screen = fbcon_menu_begin(t->count + 3);
	printf("\n" AMPIE_NAME ": which system?\n\n");
	for (unsigned i = 0; i < t->count; i++) {
		printf("  %u  %s\n", i + 1, t->systems[i].title);
	}
	printf("\nA number starts that one; or the arrow keys and Enter.\n");
	if (on_screen) {
		hint(t, usb);
	}
	/* What was typed before the question is no answer: go on after 0.1 s of silence, 1 s at most. */
	uint64_t start = read_cntpct(), quiet = start;
	for (uint64_t now = start; now - quiet < hz / 10 && now - start < hz; now = read_cntpct()) {
		if (uart_getc() >= 0) {
			quiet = now;
		}
	}

	struct menu_keys keys = { 0 };
	uint64_t until = read_cntpct() + t->seconds * hz, shown = UINT64_MAX, left;
	enum menu_action action = MENU_NOTHING;
	unsigned keyboards = 0;
	do {
		uint64_t now = read_cntpct();
		left = now < until ? (until - now + hz - 1) / hz : 0;
		int c = uart_getc();
		if (c < 0 && usb) {
			c = usbkbd_getc();
			if (usbkbd_count() != keyboards) {
				keyboards = usbkbd_count();
				if (on_screen) {
					hint(t, usb);
				}
			}
		}
		action = c >= 0 ? menu_key(t, &keys, (uint8_t)c) : MENU_NOTHING;
		if (action == MENU_MOVED) {
			until = now + MENU_SECONDS_MOVED * hz;
			left = MENU_SECONDS_MOVED;
		}
		if (left != shown || action != MENU_NOTHING) {
			shown = left;
			fallback_renew();       /* a watchdog of a fallback boot must not count the wait */
			serial_status(t, left, left == 0 || action == MENU_START);
			if (on_screen) {
				screen(t, left);
			}
		}
	} while (left > 0 && action != MENU_START);
	fallback_renew();
	if (on_screen) {
		fbcon_menu_end();
	}
}
#endif
