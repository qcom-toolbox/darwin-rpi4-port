/*
 * SPDX-License-Identifier: BSD-2-Clause
 * darwin-rpi4 M14: the switch of the sampling profiler, see osfmk/arm64/a72_prof.c. Both for root only.
 */
#include <pexpert/arm64/board_config.h>

#if defined(ARM64_BOARD_CONFIG_BCM2711)
#include <sys/kauth.h>
#include <sys/param.h>
#include <sys/proc.h>
#include <sys/sysctl.h>

extern int a72_prof_set(uint32_t us);
extern uint32_t a72_prof_get(void);
extern const void *a72_prof_notes(size_t *size);

static int
a72_prof_sysctl SYSCTL_HANDLER_ARGS
{
#pragma unused(arg1, arg2)
	int us = (int)a72_prof_get();
	int error = sysctl_handle_int(oidp, &us, 0, req);

	return error != 0 || req->newptr == USER_ADDR_NULL ? error : a72_prof_set((uint32_t)us);
}
SYSCTL_PROC(_kern, OID_AUTO, pieprof, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, NULL, 0, a72_prof_sysctl, "I", "sampling profiler: microseconds between two notes, 0 = off");

static int
a72_prof_data_sysctl SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp, arg1, arg2)
	size_t size;
	const void *notes = a72_prof_notes(&size);

	if (proc_suser(req->p) != 0) {
		return EPERM;
	}
	return size == 0 ? ENOENT : SYSCTL_OUT(req, notes, size);
}
SYSCTL_PROC(_kern, OID_AUTO, pieprof_data, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED, NULL, 0, a72_prof_data_sysctl, "S,note", "sampling profiler: the notes");
#endif /* ARM64_BOARD_CONFIG_BCM2711 */
