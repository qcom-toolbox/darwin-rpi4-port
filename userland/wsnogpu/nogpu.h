// SPDX-License-Identifier: BSD-2-Clause
// Shared by wsnogpu.c and cisw.c. Apple's frameworks ask some things once (dispatch_once) and keep the answer in a byte
// of their data. set_answer() puts the answer there first: in this process's memory only, and only in the exact
// version of the framework (LC_UUID) whose offsets are known. Apple's files stay as they are.
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stdint.h>
#include <unistd.h>

#define SAY(s) write(2, s "\n", sizeof(s "\n") - 1)

// symbol: anything the framework exports. The offsets count from its Mach-O header. 0: not that version.
static int
set_answer(const void *symbol, const uint8_t uuid[16], uintptr_t once, uintptr_t answer, uint8_t value)
{
	Dl_info info;
	if (!dladdr(__builtin_ptrauth_strip((void *)symbol, 0), &info)) {
		return 0;
	}
	const struct mach_header_64 *mh = info.dli_fbase;
	const uint8_t *p = (const void *)(mh + 1);
	for (uint32_t i = 0; i < mh->ncmds; i++, p += ((const struct load_command *)p)->cmdsize) {
		if (((const struct load_command *)p)->cmd == LC_UUID) {
			for (int k = 0; k < 16; k++) {
				if (p[8 + k] != uuid[k]) {
					return 0;
				}
			}
			*(volatile uint8_t *)((uintptr_t)mh + answer) = value;
			*(volatile int64_t *)((uintptr_t)mh + once) = -1;         // dispatch_once: done
			return 1;
		}
	}
	return 0;
}
