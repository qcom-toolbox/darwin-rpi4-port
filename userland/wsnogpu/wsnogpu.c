// SPDX-License-Identifier: BSD-2-Clause
// M13: loaded only into WindowServer (DYLD_INSERT_LIBRARIES in its launchd job).
// SkyLight has a software compositor and a Metal one. It asks once whether Metal is there, and where no GPU driver
// exists it waits 30 s and aborts. This answers "no" beforehand, unless the kernel says that WindowServer may use the GPU
// (boot argument macgpu=1, xnu/graphics/PIEV3D.cpp) and the Metal plug-in is there. The way back to drawing with the CPU,
// as root: sysctl kern.macgpu=0, then killall -HUP WindowServer. The kernel takes it by itself after three starts in a row
// that did not last.
#include "nogpu.h"

extern int SLXServer(int, char **);
extern int sysctlbyname(const char *, void *, size_t *, void *, size_t);
#define PLUGIN "/System/Library/Extensions/MalumV3DMetal.bundle/Contents/MacOS/MalumV3DMetal"

// SkyLight of XNU 26.5 (25F71), arm64e
static const uint8_t kUUID[16] = { 0x6f, 0x19, 0x78, 0xa2, 0x1b, 0x8a, 0x3a, 0x44, 0x90, 0x3d, 0x53, 0x2e, 0xed, 0x71, 0x06, 0xeb };
enum { kOnce = 0x6305a3b8, kCanMetal = 0x6305a3b4 };

__attribute__((constructor)) static void
start(void)
{
	int gpu = 0;
	size_t size = sizeof(gpu);
	if (access(PLUGIN, R_OK) == 0 && sysctlbyname("kern.macgpu", &gpu, &size, 0, 0) == 0 && gpu > 0) {
		SAY("wsnogpu: the GPU draws");
		return;
	}
	if (set_answer((void *)SLXServer, kUUID, kOnce, kCanMetal, 0)) {
		SAY("wsnogpu: software compositor");
	} else {
		SAY("wsnogpu: another SkyLight version; nothing changed");
	}
}
