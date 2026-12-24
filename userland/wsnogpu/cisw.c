// SPDX-License-Identifier: BSD-2-Clause
// M13: loaded only into iconservicesagent (DYLD_INSERT_LIBRARIES in its launchd job).
// CoreImage can render on the CPU, but without a Metal device it does so only for callers that ask for it; the others
// get no context at all, and the folders with a symbol on them (Desktop, Documents, ...) no icon. For widgets it always
// takes the CPU: this answers its question "is this a widget?" with yes. Not needed once a Metal driver exists.
#include "nogpu.h"

extern const void *const kCIContextUseSoftwareRenderer;

// CoreImage of XNU 26.5 (25F71), arm64e
static const uint8_t kUUID[16] = { 0x49, 0x17, 0x9c, 0xfd, 0xde, 0x4f, 0x3c, 0x89, 0x91, 0x39, 0x1f, 0xfc, 0xca, 0xbd, 0x1a, 0xc2 };
enum { kOnce = 0x5edd9e18, kIsWidget = 0x5edd9420 };

__attribute__((constructor)) static void
start(void)
{
	if (!set_answer(&kCIContextUseSoftwareRenderer, kUUID, kOnce, kIsWidget, 1)) {
		SAY("cisw: another CoreImage version; nothing changed");
	}
}
