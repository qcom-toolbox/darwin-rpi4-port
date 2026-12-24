// SPDX-License-Identifier: BSD-2-Clause
// M13: loaded only into WindowServer (DYLD_INSERT_LIBRARIES in its launchd job).
// SkyLight has a software compositor and a Metal one. It asks once whether Metal is there, and where no GPU driver
// exists it waits 30 s and aborts. This answers "no" beforehand. Remove it from the job when the V3D Metal driver
// exists.
#include "nogpu.h"

extern int SLXServer(int, char **);

// SkyLight of XNU 26.5 (25F71), arm64e
static const uint8_t kUUID[16] = { 0x6f, 0x19, 0x78, 0xa2, 0x1b, 0x8a, 0x3a, 0x44, 0x90, 0x3d, 0x53, 0x2e, 0xed, 0x71, 0x06, 0xeb };
enum { kOnce = 0x6305a3b8, kCanMetal = 0x6305a3b4 };

__attribute__((constructor)) static void
start(void)
{
	if (set_answer((void *)SLXServer, kUUID, kOnce, kCanMetal, 0)) {
		SAY("wsnogpu: no GPU driver: software compositor");
	} else {
		SAY("wsnogpu: another SkyLight version; nothing changed");
	}
}
