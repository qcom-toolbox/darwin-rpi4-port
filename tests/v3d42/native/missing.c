/* SPDX-License-Identifier: BSD-2-Clause
 * M14: ProjectMalum's test of the graphics layer (malum-metal/tools/gpu_test) uses a checker and a printer of command
 * lists that are not in the published sources. Here is what it takes to build it without them: nothing is checked. */
#include <stdio.h>
#include <string.h>
#include "mfv3d.h"

uint32_t
mf_validate_submit(struct mf_device *dev, const struct mf_submit_cl *submit, struct mf_bo *const *bos, uint32_t count,
    struct mf_cl_stats *stats, FILE *log)
{
	(void)dev; (void)submit; (void)bos; (void)count; (void)log;
	memset(stats, 0, sizeof(*stats));
	return 0;
}

void
mf_clif_dump(struct mf_device *dev, const struct mf_submit_cl *submit, struct mf_bo *const *bos, uint32_t count, FILE *out,
    bool all)
{
	(void)dev; (void)submit; (void)bos; (void)count; (void)out; (void)all;
}
