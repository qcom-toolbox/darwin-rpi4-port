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

static const struct { uint8_t uuid[16]; uint32_t once, canMetal; } kSkyLight[] = {              // arm64e
	{ { 0x6f, 0x19, 0x78, 0xa2, 0x1b, 0x8a, 0x3a, 0x44, 0x90, 0x3d, 0x53, 0x2e, 0xed, 0x71, 0x06, 0xeb }, 0x6305a3b8, 0x6305a3b4 }, // 26.5 (25F71)
	{ { 0xc0, 0xfd, 0xf8, 0x6c, 0xf9, 0x60, 0x37, 0xa3, 0xa3, 0x80, 0xdb, 0x87, 0x00, 0xd4, 0x38, 0x01 }, 0x51184378, 0x51184370 }, // 12.6 (21G115)
};

__attribute__((constructor)) static void
start(void)
{
	int gpu = 0;
	size_t size = sizeof(gpu);
	if (access(PLUGIN, R_OK) == 0 && sysctlbyname("kern.macgpu", &gpu, &size, 0, 0) == 0 && gpu > 0) {
		SAY("wsnogpu: the GPU draws");
		return;
	}
	for (unsigned i = 0; i < sizeof(kSkyLight) / sizeof(kSkyLight[0]); i++) {
		if (set_answer((void *)SLXServer, kSkyLight[i].uuid, kSkyLight[i].once, kSkyLight[i].canMetal, 0)) {
			SAY("wsnogpu: software compositor");
			return;
		}
	}
	SAY("wsnogpu: another SkyLight version; nothing changed");
}
