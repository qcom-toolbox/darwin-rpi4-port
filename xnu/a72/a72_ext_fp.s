/*
 * SPDX-License-Identifier: BSD-2-Clause
 * darwin-rpi4 M12 U1b: double-precision helper for the Cortex-A72's FP16/FCMLA emulation
 * (a72_ext.c). The kernel's C code is built without FP; this runs one scalar operation with a
 * given FPCR, IRQ/FIQ masked, v0-v2 only, and returns the raw FPSR flags it raised.
 *
 *   uint64_t a72_dop(uint32_t op, uint64_t a, uint64_t b, uint64_t c, uint32_t fpcr, uint32_t *flags)
 *
 * Only ARMv8.0 instructions: double-precision arithmetic, FCVT between half and double, FMADD
 * single/double. a/b/c are raw bits (doubles, or a half in the low 16 bits, or an integer).
 */
#include <pexpert/arm64/board_config.h>
#if defined(ARM64_BOARD_CONFIG_BCM2711)
#include <arm64/asm.h>
	.text
	.align	2
	.globl	EXT(a72_dop)
LEXT(a72_dop)
	mrs	x14, DAIF
	msr	DAIFSet, #3
	mrs	x9, FPCR
	mrs	x10, FPSR
	mov	w4, w4
	msr	FPCR, x4
	msr	FPSR, xzr
	fmov	d0, x1
	fmov	d1, x2
	fmov	d2, x3
	adr	x11, Ltable
	cmp	w0, #(Ltable_end - Ltable) / 4
	b.hs	Lbad
	add	x11, x11, x0, lsl #2
	br	x11
Ltable:
	b	Ladd		/*  0 */
	b	Lsub		/*  1 */
	b	Lmul		/*  2 */
	b	Ldiv		/*  3 */
	b	Lsqrt		/*  4 */
	b	Lfma		/*  5: a * b + c */
	b	Lmulx		/*  6 */
	b	Lrecps		/*  7 */
	b	Lrsqrts		/*  8 */
	b	Lscvtf		/*  9: int64 a -> double */
	b	Lucvtf		/* 10 */
	b	Lfcvtzs		/* 11: double a -> int64 (toward zero, saturating) */
	b	Lfcvtzu		/* 12 */
	b	Lfrintn		/* 13 */
	b	Lfrintp		/* 14 */
	b	Lfrintm		/* 15 */
	b	Lfrintz		/* 16 */
	b	Lfrinta		/* 17 */
	b	Lfrintx		/* 18 */
	b	Lfrinti		/* 19 */
	b	Lh2d		/* 20: half (low 16 bits of a) -> double, exact */
	b	Ld2h		/* 21: double a -> half (rounded under fpcr) */
	b	Lfma_s		/* 22: single a + b * c (FMADD s), for FCMLA .4S */
	b	Lfma_d		/* 23: double a + b * c, for FCMLA .2D */
	b	Lfcvtzs32	/* 24: double a -> int32 */
	b	Lfcvtzu32	/* 25 */
	b	Lfcvtzs16	/* 26: double a -> int16, saturating (vector FCVTZS .8H) */
	b	Lfcvtzu16	/* 27 */
	b	Lfrecpe		/* 28 */
	b	Lfrsqrte	/* 29 */
	b	Ls2d		/* 30: single (low 32 bits of a) -> double */
	b	Ld2s		/* 31: double a -> single */
Ltable_end:
Ladd:	fadd	d0, d0, d1
	b	Ldone
Lsub:	fsub	d0, d0, d1
	b	Ldone
Lmul:	fmul	d0, d0, d1
	b	Ldone
Ldiv:	fdiv	d0, d0, d1
	b	Ldone
Lsqrt:	fsqrt	d0, d0
	b	Ldone
Lfma:	fmadd	d0, d0, d1, d2
	b	Ldone
Lmulx:	fmulx	d0, d0, d1
	b	Ldone
Lrecps:	frecps	d0, d0, d1
	b	Ldone
Lrsqrts: frsqrts d0, d0, d1
	b	Ldone
Lscvtf:	scvtf	d0, x1
	b	Ldone
Lucvtf:	ucvtf	d0, x1
	b	Ldone
Lfcvtzs: fcvtzs	x1, d0
	fmov	d0, x1
	b	Ldone
Lfcvtzu: fcvtzu	x1, d0
	fmov	d0, x1
	b	Ldone
Lfrintn: frintn	d0, d0
	b	Ldone
Lfrintp: frintp	d0, d0
	b	Ldone
Lfrintm: frintm	d0, d0
	b	Ldone
Lfrintz: frintz	d0, d0
	b	Ldone
Lfrinta: frinta	d0, d0
	b	Ldone
Lfrintx: frintx	d0, d0
	b	Ldone
Lfrinti: frinti	d0, d0
	b	Ldone
Lh2d:	fmov	s0, w1
	fcvt	d0, h0
	b	Ldone
Ld2h:	fcvt	h0, d0
	fmov	w1, s0
	and	w1, w1, #0xffff
	fmov	d0, x1
	b	Ldone
Lfma_s:	fmov	s0, w1
	fmov	s1, w2
	fmov	s2, w3
	fmadd	s0, s1, s2, s0
	fmov	w1, s0
	fmov	d0, x1
	b	Ldone
Lfma_d:	fmadd	d0, d1, d2, d0
	b	Ldone
Lfcvtzs32: fcvtzs w1, d0
	fmov	d0, x1
	b	Ldone
Lfcvtzu32: fcvtzu w1, d0
	fmov	d0, x1
	b	Ldone
Lfcvtzs16: fcvtzs x1, d0			/* saturate to int16 below, in C? no: here */
	mov	x11, #32767
	cmp	x1, x11
	b.le	1f
	mov	x1, x11
	mrs	x12, FPSR
	orr	x12, x12, #1			/* IOC */
	msr	FPSR, x12
1:	mov	x11, #-32768
	cmp	x1, x11
	b.ge	2f
	mov	x1, x11
	mrs	x12, FPSR
	orr	x12, x12, #1
	msr	FPSR, x12
2:	and	x1, x1, #0xffff
	fmov	d0, x1
	b	Ldone
Lfcvtzu16: fcvtzu x1, d0
	mov	x11, #65535
	cmp	x1, x11
	b.ls	1f
	mov	x1, x11
	mrs	x12, FPSR
	orr	x12, x12, #1
	msr	FPSR, x12
1:	fmov	d0, x1
	b	Ldone
Lfrecpe: frecpe	d0, d0
	b	Ldone
Lfrsqrte: frsqrte d0, d0
	b	Ldone
Ls2d:	fmov	s0, w1
	fcvt	d0, s0
	b	Ldone
Ld2s:	fcvt	s0, d0
	fmov	w1, s0
	fmov	d0, x1
	b	Ldone
Lbad:	movz	x0, #0
	b	Lout
Ldone:	fmov	x0, d0
Lout:	mrs	x12, FPSR
	str	w12, [x5]
	msr	FPCR, x9
	msr	FPSR, x10
	msr	DAIF, x14
	ret
#endif /* BCM2711 */
