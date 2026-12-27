/* SPDX-License-Identifier: BSD-2-Clause */
/* menu.c's table and keys on the build host (make test). */
#include <stdio.h>
#include <string.h>

#include "menu.h"

static int failed;

static void
check(const char *name, bool ok)
{
	printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
	failed |= !ok;
}

#define A "system\tmacos26\tXNU 26.5\trd=disk0s4 serial=3\n"
#define B "system\tmacos12\tXNU 12.6\trd=disk0s2 serial=3 macos12=1\n"
#define GOOD "timeout 10\ndefault macos12\n" A B

static bool
refused(const char *text)
{
	struct menu_table t;
	bool ok = menu_parse(text, strlen(text) + 1, &t);
	return !ok && t.count == 0;
}

static bool
args_are(const struct menu_table *t, unsigned i, const char *want)
{
	return t->systems[i].args_len == strlen(want) && !memcmp(t->systems[i].args, want, strlen(want));
}

/* Type keys at a fresh menu with n systems; the action of the last one, and where the mark is. */
static bool
typed(unsigned n, const char *keys, enum menu_action want, unsigned chosen)
{
	struct menu_table t = { .count = n, .seconds = 10 };
	struct menu_keys k = { 0 };
	enum menu_action a = MENU_NOTHING;
	for (; *keys; keys++) {
		a = menu_key(&t, &k, (uint8_t)*keys);
		if (a == MENU_START && keys[1]) {
			return false;           /* started before the end */
		}
	}
	return a == want && t.chosen == chosen;
}

int
main(void)
{
	struct menu_table t;

	check("two systems", menu_parse(GOOD, sizeof(GOOD), &t) && t.count == 2 && t.seconds == 10 && t.chosen == 1);
	check("names and titles", !strcmp(t.systems[0].name, "macos26") && !strcmp(t.systems[1].title, "XNU 12.6"));
	check("boot-args end with the line", args_are(&t, 0, "rd=disk0s4 serial=3") &&
	    args_are(&t, 1, "rd=disk0s2 serial=3 macos12=1"));
	check("found by name, or not", menu_find(&t, "macos26") == 0 && menu_find(&t, "macos") == 2 && menu_find(&t, "") == 2);
	check("without the NUL at the end", menu_parse(GOOD, sizeof(GOOD) - 1, &t) && t.count == 2);
	static const char bare[] = "timeout 0\ndefault a\nsystem\ta\tA\t\n";
	check("no boot-args", menu_parse(bare, sizeof(bare), &t) && t.count == 1 && t.systems[0].args_len == 0);

	check("refused: empty", refused(""));
	check("refused: no systems", refused("timeout 10\ndefault a\n"));
	check("refused: no default", refused("timeout 10\n" A B));
	check("refused: unknown default", refused("timeout 10\ndefault linux\n" A B));
	check("refused: no timeout", refused("default macos12\n" A B));
	check("refused: timeout not a number", refused("timeout 1x\ndefault macos12\n" A B));
	check("refused: timeout far too long", refused("timeout 99999999999\ndefault macos12\n" A B));
	check("refused: the same name twice", refused("timeout 10\ndefault macos12\n" A A B));
	check("refused: a line of another kind", refused(GOOD "colour red\n"));
	check("refused: last line cut off", refused("timeout 10\ndefault macos26\n" A "system\tmacos12\tXNU"));
	check("refused: no title", refused("timeout 10\ndefault a\nsystem\ta\t\trd=md0\n"));
	check("refused: name too long", refused("timeout 10\ndefault a\nsystem\taaaaaaaaaaaaaaaa\tA\trd=md0\n"));
	check("refused: title too long",
	    refused("timeout 10\ndefault a\nsystem\ta\t01234567890123456789012345678901234567890\trd=md0\n"));
	check("refused: a control character in the boot-args", refused("timeout 10\ndefault a\nsystem\ta\tA\trd=md0\t-v\n"));
	{
		char ten[1024] = "timeout 10\ndefault s0\n";
		for (int i = 0; i < 10; i++) {
			snprintf(ten + strlen(ten), sizeof(ten) - strlen(ten), "system\ts%d\tS\t-v\n", i);
		}
		check("refused: ten systems", refused(ten));
	}
	/* Every shortened form of a good table is refused or smaller, and never read past its end. */
	bool ok = true;
	for (size_t len = 0; len < sizeof(GOOD) - 1; len++) {
		char exact[sizeof(GOOD)];
		memset(exact, 'x', sizeof(exact));
		memcpy(exact, GOOD, len);
		ok = ok && !menu_parse(exact, len, &t);
	}
	check("refused: cut off anywhere", ok);

	check("a number starts it", typed(2, "2", MENU_START, 1) && typed(9, "9", MENU_START, 8));
	check("a number without a system does nothing", typed(2, "3", MENU_NOTHING, 0) && typed(2, "0", MENU_NOTHING, 0));
	check("Enter starts the marked one", typed(2, "\r", MENU_START, 0) && typed(2, "\n", MENU_START, 0));
	check("arrow down, arrow up", typed(3, "\033[B", MENU_MOVED, 1) && typed(3, "\033[B\033[B\033[A", MENU_MOVED, 1));
	check("arrows go round", typed(3, "\033[A", MENU_MOVED, 2) && typed(3, "\033[B\033[B\033[B", MENU_MOVED, 0));
	check("arrows of the other kind", typed(3, "\033OB", MENU_MOVED, 1));
	check("arrow, then Enter", typed(2, "\033[B\r", MENU_START, 1));
	check("j and k", typed(3, "jj", MENU_MOVED, 2) && typed(3, "k", MENU_MOVED, 2));
	check("an arrow with Ctrl chooses nothing by its numbers", typed(9, "\033[1;5B", MENU_MOVED, 1));
	check("other special keys do nothing", typed(9, "\033[3~", MENU_NOTHING, 0) && typed(9, "\033[C", MENU_NOTHING, 0));
	check("Escape, then a number", typed(2, "\0332", MENU_START, 1));
	check("Escape twice, then an arrow", typed(2, "\033\033[B", MENU_MOVED, 1));
	check("other characters do nothing", typed(9, "xyz \t\x7f\xff\x80", MENU_NOTHING, 0));
	return failed;
}
