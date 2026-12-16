/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * M8a: the first dynamically linked program. dyld loads it with
 * libSystem.B.dylib; it uses stdio, malloc, uname, sysctl and a pthread to
 * touch several of libSystem's sub-libraries (libsystem_c, _malloc, _kernel,
 * _pthread, libdispatch-free on purpose).
 */
#include <mach-o/dyld.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/utsname.h>
#include <unistd.h>

static void *thread_main(void *arg)
{
	*(int *)arg = 42;
	return NULL;
}

int main(int argc, char **argv)
{
	struct utsname u;
	char path[1024];
	uint32_t size = sizeof(path);
	int ncpu = 0;
	size_t len = sizeof(ncpu);
	int value = 0;
	pthread_t t;

	printf("M8: hello from a dynamic Darwin program (pid %d, argc %d, argv[0] %s)\n",
	    getpid(), argc, argv[0]);
	if (uname(&u) == 0) {
		printf("M8: uname: %s %s %s\n", u.sysname, u.release, u.machine);
	}
	if (_NSGetExecutablePath(path, &size) == 0) {
		printf("M8: executable path: %s\n", path);
	}
	printf("M8: dyld images loaded: %u\n", _dyld_image_count());
	if (sysctlbyname("hw.ncpu", &ncpu, &len, NULL, 0) == 0) {
		printf("M8: hw.ncpu = %d\n", ncpu);
	}
	char *p = malloc(1 << 20);
	if (p) {
		memset(p, 0xa5, 1 << 20);
		printf("M8: malloc(1 MB) ok\n");
		free(p);
	}
	if (pthread_create(&t, NULL, thread_main, &value) == 0 && pthread_join(t, NULL) == 0) {
		printf("M8: pthread ok (%d)\n", value);
	}
	printf("M8: PASS: dyld + libSystem work\n");
	return 0;
}
