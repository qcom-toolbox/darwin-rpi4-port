/* SPDX-License-Identifier: BSD-2-Clause */
#pragma once
#include <stdint.h>
/* The answer to call 0, as in malum-kext/v3d_jobs.h; the test still uses its older name. */
struct mf_iokit_devinfo {
	uint32_t words[26];
	uint64_t fb_blits, tfu_jobs, cl_jobs, csd_jobs;
};
