/*
 * SPDX-License-Identifier: BSD-2-Clause
 * darwin-rpi4: a substitute routine ("stub") for an atomic instruction of ARMv8.1 (FEAT_LSE), which the Cortex-A72
 * lacks. CAS, SWP, LDADD, LDCLR, LDEOR and LDSET become a loop with an exclusive load and store. The instruction
 * itself is then replaced by a branch to its stub, and the stub ends in a branch to the instruction after it.
 * No register but the instruction's own results changes, and no flags. Tested against the instructions themselves by
 * tests/a72stub.
 *
 * The stub needs two or three registers for itself. They are kept on the stack, 160 bytes down: a signal handler may
 * use everything from 128 bytes below SP on, so SP itself has to move.
 */
#ifndef A72_STUB_H
#define A72_STUB_H

#define A72_STUB_WORDS 10

static inline uint32_t
a72_branch(uint64_t from, uint64_t to)
{
	return 0x14000000u | ((uint32_t)((int64_t)(to - from) >> 2) & 0x03FFFFFFu);
}

/* Is w one of the atomics that a stub can do? */
static inline bool
a72_stub_possible(uint32_t w)
{
	bool cas = (w & 0x3FA07C00) == 0x08A07C00;
	uint32_t op = (w >> 12) & 15;                           /* 0 ADD, 1 CLR, 2 EOR, 3 SET, 8 SWP; 4-7 MAX, MIN: rare */

	return ((w >> 5) & 31) != 31 && (cas || ((w & 0x3F200C00) == 0x38200000 && (op <= 3 || op == 8)));
}

/*
 * Writes the stub for w (which stands at pc) as it has to be at address at. The result is its number of words,
 * 0: not possible. Unused words become 0.
 */
static inline unsigned
a72_stub(uint32_t w, uint64_t pc, uint64_t at, uint32_t out[A72_STUB_WORDS])
{
	uint32_t rt = w & 31, rn = (w >> 5) & 31, rs = (w >> 16) & 31, size = w >> 30, op = (w >> 12) & 15;
	uint32_t sf = size == 3 ? 0x80000000u : 0, t[3], n = 0, loop, k = 0;
	bool cas = (w & 0x3FA07C00) == 0x08A07C00;
	bool acquire = (w & (cas ? 1u << 22 : 1u << 23)) != 0, release = (w & (cas ? 1u << 15 : 1u << 22)) != 0;
	/* The instruction's own register for the old value will do, if the loop does not need what is in it. */
	bool own = !cas && rt != 31 && rt != rs && rt != rn;

	for (unsigned i = 0; i < A72_STUB_WORDS; i++) {
		out[i] = 0;
	}
	if (!a72_stub_possible(w)) {
		return 0;
	}
	for (uint32_t r = 9; k < 3; r++) {                      /* x9 and up: at most x14 */
		if (r != rt && r != rn && r != rs) {
			t[k++] = r;
		}
	}
	uint32_t old = cas ? t[0] : own ? rt : t[2], next = cas ? rt : op == 8 ? rs : t[0], status = t[1];

	out[n++] = 0xA9800000u | (0x7Fu & (uint32_t)-20) << 15 | t[1] << 10 | 31 << 5 | t[0];     /* STP t0, t1, [SP, #-160]! */
	if (old == t[2]) {
		out[n++] = 0xF9000000u | 2 << 10 | 31 << 5 | t[2];                                /* STR t2, [SP, #16] */
	}
	loop = n;
	out[n++] = size << 30 | (acquire ? 0x085FFC00u : 0x085F7C00u) | rn << 5 | old;            /* LD(A)XR old, [Xn] */
	if (cas) {
		if (size >= 2) {
			out[n++] = sf | 0x4A000000u | rs << 16 | old << 5 | status;               /* EOR status, old, Rs */
		} else {
			out[n++] = 0x4B200000u | rs << 16 | size << 13 | old << 5 | status;       /* SUB ..., UXTB or UXTH */
		}
		out[n++] = sf | 0x35000000u | 3 << 5 | status;                                    /* CBNZ status, different */
	} else if (op != 8) {
		static const uint32_t alu[4] = { 0x0B000000u, 0x0A200000u, 0x4A000000u, 0x2A000000u };  /* ADD BIC EOR ORR */
		out[n++] = sf | alu[op] | rs << 16 | old << 5 | next;
	}
	out[n++] = size << 30 | (release ? 0x0800FC00u : 0x08007C00u) | status << 16 | rn << 5 | next;    /* ST(L)XR */
	out[n] = 0x35000000u | ((loop - n) & 0x7FFFFu) << 5 | status;                             /* CBNZ status, loop */
	n++;
	if (cas) {
		out[n++] = sf | 0x2A0003E0u | old << 16 | rs;                                     /* different: MOV Rs, old */
	} else if (!own) {
		if (rt != 31) {
			out[n++] = sf | 0x2A0003E0u | old << 16 | rt;                             /* MOV Rt, old */
		}
		out[n++] = 0xF9400000u | 2 << 10 | 31 << 5 | t[2];                                /* LDR t2, [SP, #16] */
	}
	out[n++] = 0xA8C00000u | 20 << 15 | t[1] << 10 | 31 << 5 | t[0];                          /* LDP t0, t1, [SP], #160 */
	out[n] = a72_branch(at + 4 * n, pc + 4);
	return n + 1;
}

#endif
