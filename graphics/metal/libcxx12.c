/* SPDX-License-Identifier: BSD-2-Clause
 * Two functions that LLVM's libraries in the plug-in take from libc++ and that XNU 12's libc++ does not have yet. They are
 * the plug-in's own on every XNU, so that one file serves 12 and 26. */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

/* std::__1::__hash_memory(void const*, unsigned long): any good hash will do (FNV-1a, 64 bits). */
__attribute__((visibility("hidden"))) size_t hash_memory(const void *p, size_t n) __asm("__ZNSt3__113__hash_memoryEPKvm");
size_t hash_memory(const void *p, size_t n)
{
	const uint8_t *b = p;
	uint64_t h = 0xcbf29ce484222325u;

	while (n--)
		h = (h ^ *b++) * 0x100000001b3u;
	return h ^ h >> 32;
}

/* std::__1::__libcpp_verbose_abort(char const*, ...): called when a check in libc++'s headers fails. */
__attribute__((visibility("hidden"), noreturn)) void verbose_abort(const char *f, ...) __asm("__ZNSt3__122__libcpp_verbose_abortEPKcz");
void verbose_abort(const char *f, ...)
{
	(void)f;
	abort();
}
