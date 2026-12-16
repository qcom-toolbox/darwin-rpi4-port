/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * M3 test payload entry. American Pi(e) enters here at EL1 with the MMU off,
 * x0 = physical address of boot_args. The image is linked at an xnu-like
 * virtual address but runs at its physical one, so only PC-relative
 * addressing is used (AArch64 small code model, no pointer data).
 */
	.section .text.start, "ax"
	.globl	_start
_start:
	msr	daifset, #0xf			// no interrupts: there are no vectors
	adrp	x1, stack_top
	add	x1, x1, :lo12:stack_top
	mov	sp, x1
	bl	m3_main
1:	wfe
	b	1b

	.section .bss
	.balign	16
	.space	16384
stack_top:
