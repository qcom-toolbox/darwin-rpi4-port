/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * M3 payload entry, Mach-O flavour (assembled for arm64-apple-darwin and
 * linked with ld64): the same code as start.S in Mach-O assembler syntax.
 * American Pi(e) enters at EL1, MMU off, x0 = boot_args.
 */
	.text
	.globl	_start
	.p2align 2
_start:
	msr	daifset, #0xf
	adrp	x1, stack_space@PAGE
	add	x1, x1, stack_space@PAGEOFF
	add	x1, x1, #16384			// the stack grows down from the end
	mov	sp, x1
	bl	_m3_main
1:	wfe
	b	1b

	.zerofill __DATA, __bss, stack_space, 16384, 4
