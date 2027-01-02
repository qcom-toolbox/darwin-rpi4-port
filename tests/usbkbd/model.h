// SPDX-License-Identifier: BSD-2-Clause
// What usbkbd.c needs from the boot loader, for a PC. See test.c.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
struct fdt_prop { const uint8_t *val; uint32_t len; };
struct fdt_node { int kind; };
struct fdt { struct fdt_node *root; };
struct fdt_prop *fdt_prop(const struct fdt_node *n, const char *name);
struct fdt_node *fdt_find_compatible(struct fdt_node *from, const char *compat);
const char *fdt_prop_str(const struct fdt_node *n, const char *name);
bool fdt_reg(const struct fdt_node *n, unsigned index, uint64_t *pa, uint64_t *size);
bool mbox_init(const struct fdt *fdt);
bool mbox_notify_xhci_reset(uint32_t pci_address);
uint64_t read_cntpct(void);
static inline uint64_t read_cntfrq(void) { return 54000000; }
static inline void dsb_sy(void) {}
static inline void dcache_clean_invalidate(uint64_t a, uint64_t b) { (void)a; (void)b; }
static inline uint32_t be32(const void *p) { const uint8_t *b = p; return (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]; }
static inline uint64_t be64(const void *p) { return (uint64_t)be32(p) << 32 | be32((const uint8_t *)p + 4); }
uint32_t r32(uint64_t pa);
void w32(uint64_t pa, uint32_t v);
