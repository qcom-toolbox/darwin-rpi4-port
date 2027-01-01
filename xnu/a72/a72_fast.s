/*
 * SPDX-License-Identifier: BSD-2-Clause
 * darwin-rpi4: a short way for pointer authentication instructions in the programs' own files.
 *
 * In the shared cache the first trap replaces such an instruction (a72_patch.c). The programs' own files are left as
 * they are, so there each RETAB, BLRAA, PACIA ... traps every time: 290 million in the first 23 minutes of XNU 12.6,
 * whose dyld is such a file too. The usual way through the kernel saves all registers, and took about a microsecond.
 * All that these instructions have to do here is to go to an address, or nothing. That needs five registers.
 *
 * el0_synchronous_vector_64_long comes here first. Everything unknown goes on to the usual way with all registers as
 * they were. Interrupts are off throughout. The instruction is read through the kernel's own map of the memory, so
 * nothing here can fault; that the page still belongs to the program is looked up before and after.
 */
#include <machine/asm.h>
#include <arm64/machine_machdep.h>
#include <arm64/proc_reg.h>
#include "assym.s"

#if defined(ARM64_BOARD_CONFIG_BCM2711)

/* struct a72_fast in a72_patch.c */
#define MAP_PA		0		/* and the length; four maps of 32 bytes, the largest first. Length 0: none */
#define MAP_VA		16
#define CACHE_START	128		/* and the length */
#define COUNTS		192		/* 64 bytes for each CPU: returns, calls and jumps, others */

	.text
	.align 6
	.globl EXT(a72_fast_trap)
LEXT(a72_fast_trap)
	stp	x0, x1, [sp, #-48]!
	mrs	x0, ESR_EL1
	lsr	w0, w0, #26
	cbnz	w0, 8f				// not "unknown instruction": a system call, a fault ...
	stp	x2, x3, [sp, #16]
	str	x4, [sp, #32]
	adrp	x2, EXT(a72_fast)@page
	add	x2, x2, EXT(a72_fast)@pageoff
	mrs	x1, ELR_EL1
	ldp	x3, x4, [x2, #CACHE_START]
	sub	x3, x1, x3
	cmp	x3, x4
	b.lo	7f				// the shared cache: to be replaced
	at	s1e0r, x1
	isb
	mrs	x0, PAR_EL1
	tbnz	w0, #0, 7f
	and	x0, x0, #0xfffffffff000
.irp	n, 0, 1, 2, 3
	ldp	x3, x4, [x2, #(MAP_PA + 32 * \n)]
	sub	x3, x0, x3
	cmp	x3, x4
	ldr	x4, [x2, #(MAP_VA + 32 * \n)]
	b.lo	9f
.endr
	b	7f
9:	add	x3, x3, x4
	and	x4, x1, #0xffc
	ldr	w3, [x3, x4]			// the instruction
	cbz	w3, 7f				// with the isb: read before the page is looked up again
	isb
	at	s1e0r, x1
	isb
	mrs	x4, PAR_EL1
	tbnz	w4, #0, 7f
	and	x4, x4, #0xfffffffff000
	cmp	x4, x0
	b.ne	7f

	orr	w0, w3, #0x400			// RETAA d65f0bff, RETAB d65f0fff
	mov	w4, #0x0fff
	movk	w4, #0xd65f, lsl #16
	cmp	w0, w4
	b.eq	1f
	mov	w4, #0xf800			// BRAA, BRAB, BLRAA, BLRAB and their Z forms
	movk	w4, #0xfe9f, lsl #16
	and	w0, w3, w4
	mov	w4, #0x0800
	movk	w4, #0xd61f, lsl #16
	cmp	w0, w4
	b.eq	2f
	and	w0, w3, #0xffff8000		// PACIA ... AUTDZB, XPACI, XPACD: nothing to do
	mov	w4, #0xdac10000
	cmp	w0, w4
	b.ne	7f
	ubfx	w0, w3, #10, #6
	cmp	w0, #17
	b.hi	7f
	add	x1, x1, #4
	mov	w4, #16
	b	6f

1:	mov	x1, x30
	mov	w4, #0
	b	6f

2:	tbnz	w3, #22, 7f			// RETAx with other bits, ERETAx
	ubfx	w0, w3, #5, #5			// the register with the address
	adr	x4, 3f
	add	x4, x4, x0, lsl #3
	br	x4
3:
	ldr	x4, [sp, #0]
	b	4f
	ldr	x4, [sp, #8]
	b	4f
	ldr	x4, [sp, #16]
	b	4f
	ldr	x4, [sp, #24]
	b	4f
	ldr	x4, [sp, #32]
	b	4f
.irp	n, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28
	mov	x4, x\n
	b	4f
.endr
	mov	x4, fp
	b	4f
	mov	x4, lr
	b	4f
	mov	x4, xzr
	b	4f
4:	tbz	w3, #21, 5f
	add	lr, x1, #4			// BLRA
5:	mov	x1, x4
	mov	w4, #8

6:	msr	ELR_EL1, x1
	mrs	x0, MPIDR_EL1			// count it
	and	x0, x0, #3
	add	x2, x2, x0, lsl #6
	add	x2, x2, x4
	ldr	x0, [x2, #COUNTS]
	add	x0, x0, #1
	str	x0, [x2, #COUNTS]
	ldr	x4, [sp, #32]
	ldp	x2, x3, [sp, #16]
	ldp	x0, x1, [sp], #48
	ERET_NO_STRAIGHT_LINE_SPECULATION

7:	ldr	x4, [sp, #32]
	ldp	x2, x3, [sp, #16]
8:	ldp	x0, x1, [sp], #48
	b	EXT(a72_slow_trap)

#endif /* BCM2711 */
