// SPDX-License-Identifier: BSD-2-Clause
// What the GPU really did: the kernel's own count of finished jobs (xnu/graphics/PIEV3D.cpp), once a second. Root only.
//   gpuload [SECONDS]
#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct info {                                           // GPUInfo there
	uint32_t before[16], hz[3], temperature, throttled, test[5];
	uint64_t shown, copies, renders, computes;
};
_Static_assert(sizeof(struct info) == 136, "as in the kernel");

int main(int argc, char **argv) {
	io_connect_t c = 0;
	io_service_t s = IOServiceGetMatchingService(0, IOServiceMatching("PIEV3D"));
	kern_return_t r = s ? IOServiceOpen(s, mach_task_self(), 0, &c) : KERN_FAILURE;
	if (r) { printf("gpuload: cannot open the GPU: 0x%x\n", r); return 1; }
	struct info i[2] = {};
	uint64_t q[2][10] = {};
	const int n = argc > 1 ? atoi(argv[1]) : 1;
	for (int k = 0; k <= n; k++) {
		size_t z = sizeof(i[0]);
		uint32_t m = 6;
		r = IOConnectCallStructMethod(c, 0, NULL, 0, &i[1], &z);
		if (!r) r = IOConnectCallScalarMethod(c, 15, NULL, 0, q[1], &m);
		if (r) { printf("gpuload: 0x%x\n", r); return 1; }
		if (!k) printf("since the start: %llu render, %llu compute, %llu copy jobs, %llu failed; clock %u MHz\n", i[1].renders, i[1].computes, i[1].copies, q[1][3], i[1].hz[0] / 1000000);
		else printf("in 1 s: %llu render, %llu compute, %llu copy, %llu failed\n", i[1].renders - i[0].renders, i[1].computes - i[0].computes,
		    i[1].copies - i[0].copies, q[1][3] - q[0][3]);
		fflush(stdout);
		memcpy(&i[0], &i[1], sizeof(i[0]));
		memcpy(q[0], q[1], sizeof(q[0]));
		if (k < n) sleep(1);
	}
	return 0;
}
