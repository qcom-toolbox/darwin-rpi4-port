/* SPDX-License-Identifier: BSD-2-Clause */
#pragma once
#include <stddef.h>
/* Stand-in for the tests on the PC: no such value. */
static inline int sysctlbyname(const char *n, void *o, size_t *ol, void *w, size_t wl) { (void)n; (void)o; (void)ol; (void)w; (void)wl; return -1; }
