/* SPDX-License-Identifier: BSD-2-Clause */
/* American Pi(e): which system to start, from the bundle's table (menu.c). */
#ifndef AMPIE_MENU_H
#define AMPIE_MENU_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MENU_SYSTEMS_MAX        9       /* one key each */
#define MENU_NAME_MAX           16      /* with the NUL */
#define MENU_TITLE_MAX          41
#define MENU_SECONDS_MAX        600
#define MENU_SECONDS_MOVED      60      /* the countdown after an arrow key */

struct menu_system {
	char name[MENU_NAME_MAX];
	char title[MENU_TITLE_MAX];
	const char *args;               /* in the table, not NUL-terminated */
	size_t args_len;
};

struct menu_table {
	struct menu_system systems[MENU_SYSTEMS_MAX];
	unsigned count;
	unsigned chosen;                /* the default until menu_run() */
	uint32_t seconds;               /* 0: start the default at once */
};

struct menu_keys {
	uint8_t escape;                 /* how far into an escape sequence */
};

enum menu_action {
	MENU_NOTHING,
	MENU_MOVED,
	MENU_START,
};

/* The table of the bundle's "systems" entry; false (and an empty table) if any of it is wrong. */
bool menu_parse(const char *text, size_t len, struct menu_table *t);
/* The system of that name, or t->count. */
unsigned menu_find(const struct menu_table *t, const char *name);
/* What a character from the serial console does. */
enum menu_action menu_key(struct menu_table *t, struct menu_keys *k, uint8_t c);

/*
 * Show the menu on the screen and the serial console until a key or the end of the countdown decides.
 * usb: usbkbd_start() found a controller.
 */
void menu_run(struct menu_table *t, bool usb);
#endif
