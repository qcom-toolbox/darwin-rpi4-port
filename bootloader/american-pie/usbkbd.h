/* SPDX-License-Identifier: BSD-2-Clause */
/* American Pi(e): USB keyboards for the menu (usbkbd.c). */
#ifndef AMPIE_USBKBD_H
#define AMPIE_USBKBD_H
#include <stdbool.h>
#include <stddef.h>
#include "fdt.h"

/* Start the board's USB controller. False if it has none that this driver knows, or if it does not start. */
bool usbkbd_start(const struct fdt *fdt);

/*
 * The next key as the character that means the same on the serial console ('1' to '9', 'j' and 'k' for the arrows, '\r'),
 * or -1. Looks for new keyboards too, which can take a few tenths of a second; otherwise it does not wait.
 */
int usbkbd_getc(void);

/* How many keyboards answer. */
unsigned usbkbd_count(void);

/* Put the controller back to how the firmware hands it over: it no longer touches memory. */
void usbkbd_stop(void);

/* What happened, in a few characters, for the kernel's boot-args; "" if there was nothing to try. */
void usbkbd_report(char *buf, size_t size);
#endif
