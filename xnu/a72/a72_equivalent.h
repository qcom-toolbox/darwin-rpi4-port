/*
 * SPDX-License-Identifier: BSD-2-Clause
 * darwin-rpi4: instructions the Cortex-A72 lacks that have an equivalent of the same size. No key signs
 * anything on this chip (the PAC* hints do nothing), so authentication always "succeeds": RETAB is RET.
 * Tested against the assembler by tests/a72patch.
 */
#ifndef A72_EQUIVALENT_H
#define A72_EQUIVALENT_H

#define A72_NOP 0xD503201Fu
#define A72_RET 0xD65F03C0u
#define A72_ISB 0xD5033FDFu
#define A72_DIT_ON 0xD2A02000u                          /* MOVZ Xt, #0x100, LSL #16: DIT is on, for XNU 12 */

/* The replacement for w, or 0: w has none (or none is needed). */
static inline uint32_t
a72_equivalent(uint32_t w)
{
	uint32_t rt = w & 31, rn = (w >> 5) & 31;

	if ((w & 0xFFFFFBFF) == 0xD65F0BFF) {                   /* RETAA, RETAB */
		return A72_RET;
	}
	if ((w & 0xFEFFF800) == 0xD61F0800) {                   /* BRAA, BRAAZ, ... */
		return 0xD61F0000 | rn << 5;
	}
	if ((w & 0xFEFFF800) == 0xD63F0800) {                   /* BLRAA, BLRAAZ, ... */
		return 0xD63F0000 | rn << 5;
	}
	if ((w & 0xFF200400) == 0xF8200400) {                   /* LDRAA, LDRAB: offset = imm10 * 8, signed */
		int32_t imm = (int32_t)(((w >> 12) & 0x1ff) | ((w >> 22) & 1) << 9);
		bool writeback = (w & (1u << 11)) != 0;

		if (imm & 0x200) {
			imm -= 0x400;
		}
		if (imm >= 0 && !writeback) {
			return 0xF9400000 | (uint32_t)imm << 10 | rn << 5 | rt;                         /* LDR, unsigned */
		}
		if (imm >= -32 && imm <= 31 && (!writeback || rn != rt)) {
			return 0xF8400000 | ((uint32_t)(imm * 8) & 0x1ff) << 12 | rn << 5 | rt |
			       (writeback ? 0xC00u : 0);                                                /* LDUR; LDR, pre-index */
		}
		return 0;
	}
	if ((w & 0xFFFF8000) == 0xDAC10000 && ((w >> 10) & 0x3f) <= 17) {
		return A72_NOP;                                 /* PACIA..AUTDZB, XPACI, XPACD */
	}
	if ((w & 0xFFE0FC00) == 0x9AC03000) {                   /* PACGA -> LSL Xd, Xn, #32: a72_a64e.c does the same */
		return 0xD3607C00 | rn << 5 | rt;
	}
	if ((w & 0xFFFFF0FF) == 0xD503405F || (w & 0xFFFFFFE0) == 0xD51B42A0) {
		return A72_NOP;                                 /* MSR DIT */
	}
	if ((w & 0xFFFFFFE0) == 0xD53B42A0) {
		return 0xD2800000 | rt;                         /* MRS Xt, DIT -> MOVZ Xt, #0 */
	}
	if (w == 0xD50330FF) {
		return A72_ISB;                                 /* SB */
	}
	if ((w & 0x3FFFFC00) == 0x38BFC000) {                   /* LDAPR -> LDAR (stronger) */
		return 0x08DFFC00 | (w & 0xC0000000) | rn << 5 | rt;
	}
	if ((w & 0x3FFFFC00) == 0x19400000) {                   /* LDAPUR, offset 0 -> LDAR */
		return 0x08DFFC00 | (w & 0xC0000000) | rn << 5 | rt;
	}
	if ((w & 0x3FFFFC00) == 0x19000000) {                   /* STLUR, offset 0 -> STLR */
		return 0x089FFC00 | (w & 0xC0000000) | rn << 5 | rt;
	}
	return 0;
}

/* Can w be the result of a72_equivalent()? Then another CPU has just put it there. None of these can trap. */
static inline bool
a72_is_replacement(uint32_t w)
{
	return w == A72_RET || w == A72_NOP || w == A72_ISB ||
	       (w & 0xFFDFFC1F) == 0xD61F0000 ||                /* BR, BLR */
	       (w & 0xFFC00000) == 0xF9400000 ||                /* LDR, unsigned offset */
	       (w & 0xFFE00400) == 0xF8400000 ||                /* LDUR */
	       (w & 0xFFE00C00) == 0xF8400C00 ||                /* LDR, pre-index */
	       (w & 0xFFFFFFE0) == 0xD2800000 ||                /* MOVZ Xt, #0 */
	       (w & 0xFFFFFFE0) == A72_DIT_ON ||
	       (w & 0xFFFFFC00) == 0xD3607C00 ||                /* LSL #32 */
	       (w & 0x3FBFFC00) == 0x089FFC00;                  /* LDAR, STLR */
}

/*
 * objc_msgSend finds { function, selector } with one LDP, compares the selector and jumps to the function. Another
 * CPU puts new pairs there with one STP. Apple's CPUs show both halves at once (FEAT_LSE2), ARMv8.0 does not promise
 * it: the selector can be there and the function still be 0. The two EORs before the BRAB only make up a key's
 * modifier, for nothing here. The first becomes "CBZ x17, look again".
 *
 * brab: the place of the BRAB; before: how many instructions in front of it may be read. The result is the
 * instruction for brab[-2], or 0: this is not objc_msgSend's lookup.
 */
#define A72_BRAB_X17_X10 0xD71F0E2Au

static inline uint32_t
a72_msgsend_retry(const volatile uint32_t *brab, uint32_t before)
{
	if (before < 11 || brab[0] != A72_BRAB_X17_X10 ||
	    brab[-1] != 0xCA10014Au ||                          /* EOR x10, x10, x16 */
	    brab[-2] != 0xCA01014Au ||                          /* EOR x10, x10, x1 */
	    brab[-5] != 0xA8FF25B1u ||                          /* LDP x17, x9, [x13], #-16 */
	    brab[-11] != 0xF9400A0Au) {                         /* LDR x10, [x16, #0x10]: where the lookup begins */
		return 0;
	}
	return 0xB4000000u | ((uint32_t)-9 & 0x7FFFFu) << 5 | 17; /* CBZ x17, brab[-11] */
}

#endif
