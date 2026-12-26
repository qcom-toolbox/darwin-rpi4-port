/*
 * SPDX-License-Identifier: BSD-2-Clause
 * darwin-rpi4: what is on the screen? For tests over the network; only root may ask.
 *   sysctl -b kern.piescreen > file        four numbers of 32 bits (width, height, bytes per row, bits per pixel),
 *                                          then the rows; tools/piescreen.py makes a PNG of it
 * With kern.macflip the rows are put together from what the display hardware is told to show (PIEMacScanout.cpp).
 */
#include <pexpert/arm64/board_config.h>

#if defined(ARM64_BOARD_CONFIG_BCM2711)
#include <arm/machine_routines.h>
#include <kern/kalloc.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include <sys/systm.h>

extern vm_offset_t ml_io_map_wcomb(vm_offset_t physical, vm_size_t size);
extern bool PIEScreenRow(uint32_t row, uint32_t *pixels);

static int
a72_screen_sysctl SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp, arg1, arg2)
	static vm_offset_t mapped;
	PE_Video v = {};

	if (proc_suser(req->p) != 0) {
		return EPERM;
	}
	if (PE_current_console(&v) != 0 || v.v_baseAddr == 0 || v.v_rowBytes == 0 || v.v_height == 0) {
		return ENXIO;
	}
	uint32_t head[4] = { (uint32_t)v.v_width, (uint32_t)v.v_height, (uint32_t)v.v_rowBytes, (uint32_t)v.v_depth };
	size_t size = (size_t)v.v_rowBytes * v.v_height;

	if (req->oldptr == USER_ADDR_NULL) {
		return SYSCTL_OUT(req, NULL, sizeof(head) + size);
	}
	if (mapped == 0) {                      /* two at once: one mapping too many, harmless */
		mapped = ml_io_map_wcomb((vm_offset_t)(v.v_baseAddr & ~3ul), size);
	}
	uint32_t *row = kalloc_data(v.v_rowBytes, Z_WAITOK | Z_ZERO);
	if (row == NULL) {
		return ENOMEM;
	}
	int error = SYSCTL_OUT(req, head, sizeof(head));
	for (uint32_t y = 0; y < v.v_height && error == 0; y++) {
		bool ours = PIEScreenRow(y, row);
		error = SYSCTL_OUT(req, ours ? (const void *)row : (const void *)(mapped + y * v.v_rowBytes), v.v_rowBytes);
	}
	kfree_data(row, v.v_rowBytes);
	return error;
}
SYSCTL_PROC(_kern, OID_AUTO, piescreen, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED, NULL, 0, a72_screen_sysctl, "S,screen", "what is on the screen");
#endif /* ARM64_BOARD_CONFIG_BCM2711 */
