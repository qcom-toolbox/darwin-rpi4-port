// SPDX-License-Identifier: BSD-2-Clause
// M13: loaded only into WindowServer (DYLD_INSERT_LIBRARIES in its launchd job).
// SkyLight has a software compositor and a Metal one. It asks once whether Metal is there, and where no GPU driver
// exists it waits 30 s and aborts. This answers "no" beforehand, in this process's memory only: Apple's files stay
// as they are. Remove it from the job when the V3D Metal driver exists.
#include <mach-o/loader.h>
#include <stdint.h>
#include <unistd.h>

extern int SLXServer(int, char **);

// SkyLight of XNU 26.5 (25F71), arm64e; offsets from its Mach-O header
static const uint8_t kUUID[16] = { 0x6f, 0x19, 0x78, 0xa2, 0x1b, 0x8a, 0x3a, 0x44, 0x90, 0x3d, 0x53, 0x2e, 0xed, 0x71, 0x06, 0xeb };
enum { kOnce = 0x6305a3b8, kCanMetal = 0x6305a3b4 };

#define SAY(s) write(2, "wsnogpu: " s "\n", sizeof("wsnogpu: " s "\n") - 1)

__attribute__((constructor)) static void
start(void)
{
	uintptr_t base = (uintptr_t)__builtin_ptrauth_strip((void *)SLXServer, 0) & ~(uintptr_t)0xfff;
	int found = 0;
	for (int i = 0; i < 1024 && *(uint32_t *)base != MH_MAGIC_64; i++) {
		base -= 0x1000;
	}
	const struct mach_header_64 *mh = (const void *)base;
	if (mh->magic != MH_MAGIC_64) {
		SAY("SkyLight's header not found; nothing changed");
		return;
	}
	const uint8_t *p = (const void *)(mh + 1);
	for (uint32_t i = 0; i < mh->ncmds; i++, p += ((const struct load_command *)p)->cmdsize) {
		if (((const struct load_command *)p)->cmd == LC_UUID) {
			found = 1;
			for (int k = 0; k < 16; k++) {
				found &= p[8 + k] == kUUID[k];
			}
		}
	}
	if (!found) {
		SAY("another SkyLight version; nothing changed");
		return;
	}
	*(volatile uint8_t *)(base + kCanMetal) = 0;
	*(volatile int64_t *)(base + kOnce) = -1;                 // dispatch_once: done
	SAY("no GPU driver: software compositor");
}
