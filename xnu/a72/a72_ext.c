/*
 * SPDX-License-Identifier: BSD-2-Clause
 * darwin-rpi4 M12 U1b: user-mode emulation of the instruction classes XNU 26.5's userland uses
 * that the Raspberry Pi 4's Cortex-A72 (ARMv8.0 + CRC; the BCM2711 has no crypto) lacks and that
 * starbite's emulator (a72_a64e.c) leaves to another core type:
 *
 *   AES (AESE, AESD, AESMC, AESIMC)          in software (FIPS-197 tables)
 *   SHA-1, SHA-256 (all 10 instructions)     per ARM's pseudocode (FIPS 180-4 functions)
 *   PMULL, PMULL2 (64-bit, .1Q)              carry-less multiply, four bits at a time
 *   FP16 arithmetic (FEAT_FP16)              scalar and vector: see below
 *   FCMLA (vector, by element), FCADD (H)    per ARM's pseudocode, fused multiply-adds
 *   SQRDMLAH, SQRDMLSH (FEAT_RDM)            integers
 *   FRINT32Z/X, FRINT64Z/X (FEAT_FRINTTS)    in double precision, with a range check
 *   CFINV, AXFLAG, XAFLAG, RMIF, SETF8/16    the flags only (FEAT_FlagM, FEAT_FlagM2)
 *
 * FP16 method: NaN selection (FPProcessNaNs order, FPCR.DN), compares, max/min, moves, abs/neg are
 * exact integer code on the half-precision bits. Rounding operations run in double precision in
 * a72_ext_fp.s with the rounding mode forced to "toward zero" and the inexact flag OR-ed into the
 * last bit ("round to odd"); the result is then rounded once to half precision under the user's
 * FPCR. Round-to-odd with 53 >= 11 + 2 bits makes that single rounding correct for every operation,
 * the fused multiply-add included. Not modelled: FPCR.FZ16 (flush of half-precision denormals; off
 * on XNU) and the IDC flag. The reciprocal estimates come from the CPU's double-precision ones: ARM
 * prescribes the same 8-bit table for both. tools/dsc_gaps.py looks for groups that are still missing.
 */
#include <pexpert/arm64/board_config.h>

#if defined(ARM64_BOARD_CONFIG_BCM2711)
#include <mach/mach_types.h>
#include <mach/arm/thread_status.h>
#include <arm64/proc_reg.h>
#include <kern/thread.h>
#include <kern/misc_protos.h>
#include <arm/thread.h>

bool a72_ext_emulate(arm_saved_state_t *ss, uint32_t w);
bool a72_fcadd_h(arm_neon_saved_state64_t *ns, uint32_t w);
bool a72_crypto_one(arm_neon_saved_state64_t *ns, uint32_t w);
extern void a72_run(arm_saved_state_t *ss, arm_neon_saved_state64_t *ns);
void a72_log_unemulated(uint32_t w, uint64_t pc);
extern uint64_t a72_dop(uint32_t op, uint64_t a, uint64_t b, uint64_t c, uint32_t fpcr, uint32_t *flags);
extern int proc_selfpid(void);

uint64_t a72_ext_counts[4];             /* AES/SHA/PMULL, FP16, FCMLA/FCADD, unemulated */

enum { D_ADD, D_SUB, D_MUL, D_DIV, D_SQRT, D_FMA, D_MULX, D_RECPS, D_RSQRTS, D_SCVTF, D_UCVTF,
       D_FCVTZS, D_FCVTZU, D_FRINTN, D_FRINTP, D_FRINTM, D_FRINTZ, D_FRINTA, D_FRINTX, D_FRINTI,
       D_H2D, D_D2H, D_FMA_S, D_FMA_D, D_FCVTZS32, D_FCVTZU32, D_FCVTZS16, D_FCVTZU16,
       D_FRECPE, D_FRSQRTE, D_S2D, D_D2S };

#define A72_FPCR_AHP   (1u << 26)
#define A72_FPCR_DN    (1u << 25)
#define A72_FPCR_FZ    (1u << 24)
#define A72_FPCR_RMODE (3u << 22)
#define A72_FPSR_IOC   (1u << 0)
#define A72_FPSR_DZC   (1u << 1)
#define A72_FPSR_OFC   (1u << 2)
#define A72_FPSR_IXC   (1u << 4)
#define A72_FPSR_QC    (1u << 27)
#define A72_FPSR_FLAGS 0x9fu

struct fpx {
	uint32_t fpcr;          /* the user's */
	uint32_t flags;         /* raised, to be OR-ed into the user's FPSR */
};

static uint64_t
dop(struct fpx *cx, uint32_t op, uint64_t a, uint64_t b, uint64_t c, bool rto)
{
	uint32_t f = 0, fpcr = cx->fpcr & ~(A72_FPCR_AHP | A72_FPCR_FZ);
	if (rto) {
		fpcr |= A72_FPCR_RMODE;                     /* toward zero */
	}
	uint64_t r = a72_dop(op, a, b, c, fpcr, &f);
	if (rto && (r << 1) == 0) {
		/*
		 * A zero result is exact (half-precision operands cannot underflow in double), and the
		 * sign of an exact zero sum depends on the rounding mode (-0 toward minus infinity):
		 * redo it in the user's mode. Found by u1btest: fadd -65504 + 65504 under RM gave +0.
		 */
		f = 0;
		r = a72_dop(op, a, b, c, cx->fpcr & ~(A72_FPCR_AHP | A72_FPCR_FZ), &f);
	} else if (rto && (f & A72_FPSR_IXC)) {
		r |= 1;                                 /* round to odd */
		f &= ~A72_FPSR_IXC;                     /* the final rounding decides inexact */
	}
	cx->flags |= f & A72_FPSR_FLAGS;
	return r;
}

/* ---- half-precision bits ---------------------------------------------------------------- */
static bool h_nan(uint16_t h)  { return (h & 0x7c00) == 0x7c00 && (h & 0x3ff) != 0; }
static bool h_snan(uint16_t h) { return h_nan(h) && (h & 0x200) == 0; }
static bool h_inf(uint16_t h)  { return (h & 0x7fff) == 0x7c00; }
static bool h_zero(uint16_t h) { return (h & 0x7fff) == 0; }
#define H_DEFAULT_NAN 0x7e00

static uint16_t
h_quiet(struct fpx *cx, uint16_t h)
{
	return (cx->fpcr & A72_FPCR_DN) ? H_DEFAULT_NAN : (uint16_t)(h | 0x200);
}

/* FPProcessNaNs: the first signalling NaN (quietened, IOC), else the first quiet NaN. */
static bool
h_nans2(struct fpx *cx, uint16_t a, uint16_t b, uint16_t *r)
{
	if (h_snan(a)) { cx->flags |= A72_FPSR_IOC; *r = h_quiet(cx, a); return true; }
	if (h_snan(b)) { cx->flags |= A72_FPSR_IOC; *r = h_quiet(cx, b); return true; }
	if (h_nan(a))  { *r = h_quiet(cx, a); return true; }
	if (h_nan(b))  { *r = h_quiet(cx, b); return true; }
	return false;
}

static bool
h_nans1(struct fpx *cx, uint16_t a, uint16_t *r)
{
	if (h_snan(a)) { cx->flags |= A72_FPSR_IOC; *r = h_quiet(cx, a); return true; }
	if (h_nan(a))  { *r = h_quiet(cx, a); return true; }
	return false;
}

static uint64_t h2d(struct fpx *cx, uint16_t h) { return dop(cx, D_H2D, h, 0, 0, false); }
static uint16_t d2h(struct fpx *cx, uint64_t d) { return (uint16_t)dop(cx, D_D2H, d, 0, 0, false); }

/* a op b for the double-precision operations add, sub, mul, div, mulx, recps, rsqrts */
static uint16_t
h_arith2(struct fpx *cx, uint32_t op, uint16_t a, uint16_t b)
{
	uint16_t r;
	if (h_nans2(cx, a, b, &r)) {
		return r;
	}
	return d2h(cx, dop(cx, op, h2d(cx, a), h2d(cx, b), 0, true));
}

/* FPMulAdd(addend, op1, op2) = addend + op1 * op2, one rounding */
static uint16_t
h_muladd(struct fpx *cx, uint16_t addend, uint16_t op1, uint16_t op2)
{
	uint16_t r = 0;
	bool done = false;
	if (h_snan(addend))     { cx->flags |= A72_FPSR_IOC; r = h_quiet(cx, addend); done = true; }
	else if (h_snan(op1))   { cx->flags |= A72_FPSR_IOC; r = h_quiet(cx, op1); done = true; }
	else if (h_snan(op2))   { cx->flags |= A72_FPSR_IOC; r = h_quiet(cx, op2); done = true; }
	else if (h_nan(addend)) { r = h_quiet(cx, addend); done = true; }
	else if (h_nan(op1))    { r = h_quiet(cx, op1); done = true; }
	else if (h_nan(op2))    { r = h_quiet(cx, op2); done = true; }
	if (h_nan(addend) && !h_snan(addend) &&
	    ((h_inf(op1) && h_zero(op2)) || (h_zero(op1) && h_inf(op2)))) {
		cx->flags |= A72_FPSR_IOC;
		return H_DEFAULT_NAN;
	}
	if (done) {
		return r;
	}
	return d2h(cx, dop(cx, D_FMA, h2d(cx, op1), h2d(cx, op2), h2d(cx, addend), true));
}

/* ordering key for non-NaN halves: -0 and +0 both 0 */
static int32_t h_key(uint16_t h) { int32_t m = h & 0x7fff; return (h & 0x8000) ? -m : m; }

/* 0 less, 1 equal, 2 greater, 3 unordered; IOC for signalling NaNs (any NaN if signal_all) */
static unsigned
h_compare(struct fpx *cx, uint16_t a, uint16_t b, bool signal_all)
{
	if (h_nan(a) || h_nan(b)) {
		if (h_snan(a) || h_snan(b) || signal_all) {
			cx->flags |= A72_FPSR_IOC;
		}
		return 3;
	}
	int32_t ka = h_key(a), kb = h_key(b);
	return ka < kb ? 0 : ka == kb ? 1 : 2;
}

static uint16_t
h_maxmin(struct fpx *cx, uint16_t a, uint16_t b, bool max, bool nm)
{
	uint16_t r;
	if (nm) {
		bool qa = h_nan(a) && !h_snan(a), qb = h_nan(b) && !h_snan(b);
		if (qa && !h_nan(b)) { a = b; }
		else if (qb && !h_nan(a)) { b = a; }
	}
	if (h_nans2(cx, a, b, &r)) {
		return r;
	}
	if (h_zero(a) && h_zero(b)) {
		return max ? (uint16_t)(a & b & 0x8000) : (uint16_t)((a | b) & 0x8000);
	}
	int32_t ka = h_key(a), kb = h_key(b);
	return max ? (ka >= kb ? a : b) : (ka <= kb ? a : b);
}

static uint16_t
h_round(struct fpx *cx, uint32_t op, uint16_t a)
{
	uint16_t r;
	if (h_nans1(cx, a, &r)) {
		return r;
	}
	return d2h(cx, dop(cx, op, h2d(cx, a), 0, 0, op == D_SQRT));
}

static uint16_t
h_from_int(struct fpx *cx, uint64_t v, bool is_signed)
{
	return d2h(cx, dop(cx, is_signed ? D_SCVTF : D_UCVTF, v, 0, 0, true));
}

static uint64_t
h_to_int(struct fpx *cx, uint16_t h, uint32_t op)
{
	return dop(cx, op, h2d(cx, h), 0, 0, false);
}

/* FCVT{N,P,M,A}{S,U}: round with "round" (a D_FRINT*, which does not report inexact), then convert */
static uint64_t
h_to_int_by(struct fpx *cx, uint16_t h, uint32_t round, uint32_t op)
{
	struct fpx c = { cx->fpcr, 0 };
	uint64_t d = h2d(&c, h), r = dop(&c, round, d, 0, 0, false), v = dop(&c, op, r, 0, 0, false);
	if (r != d && !(c.flags & A72_FPSR_IOC)) {
		c.flags |= A72_FPSR_IXC;
	}
	cx->flags |= c.flags;
	return v;
}

/* with fbits (1 to 64) fraction bits: scaling by a power of two is exact in double precision */
static uint16_t
h_from_fixed(struct fpx *cx, uint64_t v, bool is_signed, unsigned fbits)
{
	uint64_t d = dop(cx, is_signed ? D_SCVTF : D_UCVTF, v, 0, 0, true);
	return d2h(cx, dop(cx, D_MUL, d, (uint64_t)(1023 - fbits) << 52, 0, false));
}

static uint64_t
h_to_fixed(struct fpx *cx, uint16_t h, uint32_t op, unsigned fbits)
{
	return dop(cx, op, dop(cx, D_MUL, h2d(cx, h), (uint64_t)(1023 + fbits) << 52, 0, false), 0, 0, false);
}

static uint16_t
h_recpe(struct fpx *cx, uint16_t a)
{
	uint16_t r, sign = a & 0x8000;
	if (h_nans1(cx, a, &r)) {
		return r;
	}
	if (h_inf(a)) {
		return sign;
	}
	if (h_zero(a)) {
		cx->flags |= A72_FPSR_DZC;
		return sign | 0x7c00;
	}
	if ((a & 0x7fff) < 0x100) {                             /* below 2^-16: the estimate overflows */
		unsigned rm = (cx->fpcr >> 22) & 3;             /* nearest, up, down, toward zero */
		cx->flags |= A72_FPSR_OFC | A72_FPSR_IXC;
		return sign | ((rm == 0 || (rm == 1 && !sign) || (rm == 2 && sign)) ? 0x7c00 : 0x7bff);
	}
	return d2h(cx, dop(cx, D_FRECPE, h2d(cx, a), 0, 0, false));
}

static uint16_t
h_rsqrte(struct fpx *cx, uint16_t a)
{
	uint16_t r;
	if (h_nans1(cx, a, &r)) {
		return r;
	}
	if (h_zero(a)) {
		cx->flags |= A72_FPSR_DZC;
		return (a & 0x8000) | 0x7c00;
	}
	if (a & 0x8000) {
		cx->flags |= A72_FPSR_IOC;
		return H_DEFAULT_NAN;
	}
	return h_inf(a) ? 0 : d2h(cx, dop(cx, D_FRSQRTE, h2d(cx, a), 0, 0, false));
}

static uint16_t
h_recpx(struct fpx *cx, uint16_t a)
{
	uint16_t r, e = a & 0x7c00;
	if (h_nans1(cx, a, &r)) {
		return r;
	}
	return (a & 0x8000) | (e == 0 ? 0x7800 : (~e & 0x7c00));
}

/* ---- lanes and registers -------------------------------------------------------------- */
static uint16_t lane_h(const uint8_t *v, unsigned i) { return (uint16_t)(v[2 * i] | v[2 * i + 1] << 8); }
static void set_lane_h(uint8_t *v, unsigned i, uint16_t h) { v[2 * i] = (uint8_t)h; v[2 * i + 1] = (uint8_t)(h >> 8); }

static arm_neon_saved_state64_t *
neon(void)
{
	thread_t th = current_thread();
	return th->machine.uNeon == NULL ? NULL : &th->machine.uNeon->ns_64;
}

static void get_v(arm_neon_saved_state64_t *ns, unsigned r, uint8_t v[16]) { memcpy(v, &ns->v.q[r], 16); }
static void put_v(arm_neon_saved_state64_t *ns, unsigned r, const uint8_t v[16], bool q)
{
	uint8_t t[16];
	memcpy(t, v, 16);
	if (!q) {
		memset(t + 8, 0, 8);
	}
	memcpy(&ns->v.q[r], t, 16);
}
static void put_h(arm_neon_saved_state64_t *ns, unsigned r, uint16_t h)
{
	uint8_t t[16];
	memset(t, 0, 16);
	set_lane_h(t, 0, h);
	memcpy(&ns->v.q[r], t, 16);
}

static uint64_t
xreg(arm_saved_state_t *ss, unsigned r)
{
	arm_saved_state64_t *s = saved_state64(ss);
	return r < 29 ? s->x[r] : r == 29 ? s->fp : r == 30 ? s->lr : 0;     /* 31 = XZR */
}

static void
set_xreg(arm_saved_state_t *ss, unsigned r, uint64_t v)
{
	arm_saved_state64_t *s = saved_state64(ss);
	if (r < 29) { s->x[r] = v; } else if (r == 29) { s->fp = v; } else if (r == 30) { s->lr = v; }
}

static bool
cond_holds(uint32_t cpsr, unsigned cond)
{
	bool n = cpsr >> 31 & 1, z = cpsr >> 30 & 1, c = cpsr >> 29 & 1, v = cpsr >> 28 & 1, r;
	switch (cond >> 1) {
	case 0: r = z; break;
	case 1: r = c; break;
	case 2: r = n; break;
	case 3: r = v; break;
	case 4: r = c && !z; break;
	case 5: r = n == v; break;
	case 6: r = n == v && !z; break;
	default: r = true; break;
	}
	return ((cond & 1) && cond != 15) ? !r : r;
}

static const uint32_t nzcv_of[4] = { 0x8u << 28, 0x6u << 28, 0x2u << 28, 0x3u << 28 };   /* <, =, >, unordered */

/* ---- AES (FIPS-197) ------------------------------------------------------------------- */
static const uint8_t sbox[256] = {
	0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
	0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
	0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
	0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
	0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
	0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
	0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
	0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
	0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
	0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
	0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
	0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
	0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
	0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
	0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
	0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16,
};
static uint8_t inv_sbox[256];
static bool inv_sbox_ready;

/* Four bytes at once: each times 2 in AES's field */
static uint32_t xt4(uint32_t x) { return ((x & 0x7f7f7f7f) << 1) ^ (((x >> 7) & 0x01010101) * 0x1b); }

/* AESMC for one column, its first byte in the low bits */
static uint32_t
mix_column(uint32_t x)
{
	uint32_t t = xt4(x), r8 = x >> 8 | x << 24;
	return t ^ r8 ^ (x >> 16 | x << 16) ^ (x >> 24 | x << 8) ^ xt4(r8);
}

/* state byte i = row (i % 4), column (i / 4), as the register's bytes */
static void
aes_op(unsigned op, uint8_t d[16], const uint8_t n[16])
{
	static const uint8_t from[2][16] = {                    /* ShiftRows, InvShiftRows */
		{ 0, 5, 10, 15, 4, 9, 14, 3, 8, 13, 2, 7, 12, 1, 6, 11 },
		{ 0, 13, 10, 7, 4, 1, 14, 11, 8, 5, 2, 15, 12, 9, 6, 3 },
	};
	uint8_t s[16], t[16];
	uint32_t c[4];

	if (op == 1 && !os_atomic_load(&inv_sbox_ready, acquire)) {
		for (unsigned i = 0; i < 256; i++) { inv_sbox[sbox[i]] = (uint8_t)i; }
		os_atomic_store(&inv_sbox_ready, true, release);
	}
	if (op <= 1) {                                          /* AESE, AESD: d = f(d ^ n) */
		const uint8_t *box = op ? inv_sbox : sbox;
		uint64_t a[2], b[2];
		memcpy(a, d, 16); memcpy(b, n, 16);
		a[0] ^= b[0]; a[1] ^= b[1];
		memcpy(s, a, 16);
		for (unsigned i = 0; i < 16; i++) { t[i] = box[s[from[op][i]]]; }
		memcpy(d, t, 16);
		return;
	}
	memcpy(c, n, 16);                                       /* AESMC, AESIMC: d = f(n) */
	for (unsigned i = 0; i < 4; i++) {
		if (op == 3) {                                  /* the inverse is the same after one more step */
			uint32_t u = xt4(xt4(c[i] ^ (c[i] >> 16 | c[i] << 16)));
			c[i] ^= u;
		}
		c[i] = mix_column(c[i]);
	}
	memcpy(d, c, 16);
}

/* ---- SHA-1 / SHA-256 / PMULL (64-bit) --------------------------------------------------- */
static uint32_t ror32(uint32_t x, unsigned n) { return x >> n | x << (32 - n); }
static uint32_t rol32(uint32_t x, unsigned n) { return x << n | x >> (32 - n); }
static uint32_t sha_ch(uint32_t x, uint32_t y, uint32_t z)  { return (x & y) ^ (~x & z); }
static uint32_t sha_maj(uint32_t x, uint32_t y, uint32_t z) { return (x & y) ^ (x & z) ^ (y & z); }
static uint32_t sha256_s0(uint32_t x) { return ror32(x, 7) ^ ror32(x, 18) ^ (x >> 3); }
static uint32_t sha256_s1(uint32_t x) { return ror32(x, 17) ^ ror32(x, 19) ^ (x >> 10); }

/* SHA256hash(): four rounds on X = abcd, Y = efgh; w already includes the round constants. */
static void
sha256_rounds(uint32_t x[4], uint32_t y[4], const uint32_t w[4])
{
	for (unsigned e = 0; e < 4; e++) {
		uint32_t t = y[3] + (ror32(y[0], 6) ^ ror32(y[0], 11) ^ ror32(y[0], 25)) + sha_ch(y[0], y[1], y[2]) + w[e];
		uint32_t nx3 = x[3] + t;
		uint32_t ny3 = t + (ror32(x[0], 2) ^ ror32(x[0], 13) ^ ror32(x[0], 22)) + sha_maj(x[0], x[1], x[2]);
		x[3] = x[2]; x[2] = x[1]; x[1] = x[0]; x[0] = ny3;      /* rotate Y:X left by 32 */
		y[3] = y[2]; y[2] = y[1]; y[1] = y[0]; y[0] = nx3;
	}
}

static bool
emulate_sha(arm_neon_saved_state64_t *ns, uint32_t w)
{
	unsigned rd = w & 31, rn = (w >> 5) & 31, rm = (w >> 16) & 31;
	uint32_t d[4], n[4], m[4], r[4];
	get_v(ns, rd, (uint8_t *)d); get_v(ns, rn, (uint8_t *)n); get_v(ns, rm, (uint8_t *)m);

	if ((w & 0xFFFFCC00) == 0x5E280800) {                   /* two registers */
		switch ((w >> 12) & 3) {
		case 0:                                         /* SHA1H Sd, Sn */
			r[0] = rol32(n[0], 30); r[1] = r[2] = r[3] = 0;
			break;
		case 1: {                                       /* SHA1SU1 */
			uint32_t t0 = d[0] ^ n[1], t1 = d[1] ^ n[2], t2 = d[2] ^ n[3], t3 = d[3];
			r[0] = rol32(t0, 1); r[1] = rol32(t1, 1); r[2] = rol32(t2, 1);
			r[3] = rol32(t3, 1) ^ rol32(t0, 2);
			break;
		}
		case 2:                                         /* SHA256SU0 */
			r[0] = d[0] + sha256_s0(d[1]); r[1] = d[1] + sha256_s0(d[2]);
			r[2] = d[2] + sha256_s0(d[3]); r[3] = d[3] + sha256_s0(n[0]);
			break;
		default:
			return false;
		}
		put_v(ns, rd, (uint8_t *)r, true);
		return true;
	}
	switch ((w >> 12) & 7) {                                /* three registers */
	case 0: case 1: case 2: {                               /* SHA1C, SHA1P, SHA1M: Qd, Sn, Vm.4S */
		uint32_t y = n[0];
		unsigned op = (w >> 12) & 7;
		for (unsigned e = 0; e < 4; e++) {
			uint32_t f = op == 0 ? sha_ch(d[1], d[2], d[3]) : op == 1 ? (d[1] ^ d[2] ^ d[3]) : sha_maj(d[1], d[2], d[3]);
			uint32_t t = y + rol32(d[0], 5) + f + m[e];
			y = d[3]; d[3] = d[2]; d[2] = rol32(d[1], 30); d[1] = d[0]; d[0] = t;
		}
		memcpy(r, d, 16);
		break;
	}
	case 3:                                                 /* SHA1SU0 */
		r[0] = d[2] ^ d[0] ^ m[0]; r[1] = d[3] ^ d[1] ^ m[1];
		r[2] = n[0] ^ d[2] ^ m[2]; r[3] = n[1] ^ d[3] ^ m[3];
		break;
	case 4:                                                 /* SHA256H Qd, Qn, Vm.4S */
		sha256_rounds(d, n, m);
		memcpy(r, d, 16);
		break;
	case 5:                                                 /* SHA256H2: X = Qn, Y = Qd, returns Y */
		sha256_rounds(n, d, m);
		memcpy(r, d, 16);
		break;
	case 6:                                                 /* SHA256SU1 */
		r[0] = d[0] + n[1] + sha256_s1(m[2]); r[1] = d[1] + n[2] + sha256_s1(m[3]);
		r[2] = d[2] + n[3] + sha256_s1(r[0]); r[3] = d[3] + m[0] + sha256_s1(r[1]);
		break;
	default:
		return false;
	}
	put_v(ns, rd, (uint8_t *)r, true);
	return true;
}

static void
emulate_pmull64(arm_neon_saved_state64_t *ns, uint32_t w)
{
	unsigned hi = (w >> 30) & 1;                            /* PMULL2 takes the upper halves */
	uint64_t n[2], m[2], r[2] = { 0, 0 };
	get_v(ns, (w >> 5) & 31, (uint8_t *)n); get_v(ns, (w >> 16) & 31, (uint8_t *)m);
	uint64_t a = n[hi], b = m[hi];
	uint64_t low[16] = { 0, a }, high[16] = { 0 };          /* a times 0 to 15 */
	for (unsigned i = 2; i < 16; i += 2) {
		low[i] = low[i / 2] << 1; high[i] = high[i / 2] << 1 | low[i / 2] >> 63;
		low[i + 1] = low[i] ^ a; high[i + 1] = high[i];
	}
	for (int i = 60; i >= 0; i -= 4) {
		r[1] = r[1] << 4 | r[0] >> 60;
		r[0] <<= 4;
		r[0] ^= low[(b >> i) & 15]; r[1] ^= high[(b >> i) & 15];
	}
	put_v(ns, w & 31, (uint8_t *)r, true);
}

/* ---- FCMLA / FCADD ---------------------------------------------------------------------- */
static uint64_t
lane(const uint8_t *v, unsigned i, unsigned bytes)
{
	uint64_t x = 0;
	memcpy(&x, v + i * bytes, bytes);
	return x;
}
static void set_lane(uint8_t *v, unsigned i, unsigned bytes, uint64_t x) { memcpy(v + i * bytes, &x, bytes); }
static uint64_t fneg(uint64_t x, unsigned bytes) { return x ^ (1ULL << (8 * bytes - 1)); }

static uint64_t
muladd(struct fpx *cx, unsigned bytes, uint64_t addend, uint64_t op1, uint64_t op2)
{
	if (bytes == 2) {
		return h_muladd(cx, (uint16_t)addend, (uint16_t)op1, (uint16_t)op2);
	}
	/* single/double: the CPU's own FMADD, under the user's FPCR (FZ and rounding included) */
	uint32_t f = 0;
	uint64_t r = a72_dop(bytes == 4 ? D_FMA_S : D_FMA_D, addend, op1, op2, cx->fpcr & ~A72_FPCR_AHP, &f);
	cx->flags |= f & A72_FPSR_FLAGS;
	return bytes == 4 ? (r & 0xffffffffULL) : r;
}

static bool
emulate_fcmla(arm_neon_saved_state64_t *ns, uint32_t w, bool elem)
{
	unsigned size = (w >> 22) & 3, q = (w >> 30) & 1, rot = (w >> (elem ? 13 : 11)) & 3;
	unsigned rd = w & 31, rn = (w >> 5) & 31, rm = (w >> 16) & 31;
	unsigned h = (w >> 11) & 1, l = (w >> 21) & 1, index = size == 1 ? h << 1 | l : h;
	if (size == 0 || (size == 3 && !q)) {
		return false;
	}
	if (elem && (size == 3 || (size == 2 && (l || !q)) || (size == 1 && h && !q))) {
		return false;
	}
	unsigned bytes = 1u << size, lanes = (q ? 16 : 8) / bytes;
	uint8_t n[16], m[16], d[16];
	get_v(ns, rn, n); get_v(ns, rm, m); get_v(ns, rd, d);
	struct fpx cx = { ns->fpcr, 0 };
	for (unsigned e = 0; e < lanes / 2; e++) {
		uint64_t e1, e2, e3, e4;
		unsigned me = elem ? index : e;
		uint64_t mre = lane(m, 2 * me, bytes), mim = lane(m, 2 * me + 1, bytes);
		uint64_t nre = lane(n, 2 * e, bytes), nim = lane(n, 2 * e + 1, bytes);
		switch (rot) {
		case 0:  e1 = mre;              e2 = nre; e3 = mim;              e4 = nre; break;
		case 1:  e1 = fneg(mim, bytes); e2 = nim; e3 = mre;              e4 = nim; break;
		case 2:  e1 = fneg(mre, bytes); e2 = nre; e3 = fneg(mim, bytes); e4 = nre; break;
		default: e1 = mim;              e2 = nim; e3 = fneg(mre, bytes); e4 = nim; break;
		}
		set_lane(d, 2 * e, bytes, muladd(&cx, bytes, lane(d, 2 * e, bytes), e2, e1));
		set_lane(d, 2 * e + 1, bytes, muladd(&cx, bytes, lane(d, 2 * e + 1, bytes), e4, e3));
	}
	put_v(ns, rd, d, q);
	ns->fpsr |= cx.flags;
	return true;
}

/* FCADD (vector), half precision: a72_a64e.c's emulate_fcadd hands size 1 here */
bool
a72_fcadd_h(arm_neon_saved_state64_t *ns, uint32_t w)
{
	unsigned q = (w >> 30) & 1, rot270 = (w >> 12) & 1, rd = w & 31, rn = (w >> 5) & 31, rm = (w >> 16) & 31;
	unsigned lanes = q ? 8 : 4;
	uint8_t n[16], m[16], d[16];
	get_v(ns, rn, n); get_v(ns, rm, m);
	memset(d, 0, 16);
	struct fpx cx = { ns->fpcr, 0 };
	for (unsigned e = 0; e < lanes / 2; e++) {
		uint16_t e1 = lane_h(m, 2 * e + 1), e3 = lane_h(m, 2 * e);
		if (rot270) { e3 ^= 0x8000; } else { e1 ^= 0x8000; }
		set_lane_h(d, 2 * e, h_arith2(&cx, D_ADD, lane_h(n, 2 * e), e1));
		set_lane_h(d, 2 * e + 1, h_arith2(&cx, D_ADD, lane_h(n, 2 * e + 1), e3));
	}
	put_v(ns, rd, d, q);
	ns->fpsr |= cx.flags;
	a72_ext_counts[2]++;
	return true;
}

/* ---- FP16: vector three-same, scalar three-same, by element, two-register misc ----------- */
enum { V_MAXNM, V_FMLA, V_ADD, V_MULX, V_CMEQ, V_MAX, V_RECPS, V_MINNM, V_FMLS, V_SUB, V_MIN,
       V_RSQRTS, V_MAXNMP, V_ADDP, V_MUL, V_CMGE, V_ACGE, V_MAXP, V_DIV, V_MINNMP, V_ABD, V_CMGT,
       V_ACGT, V_MINP, V_BAD };

static unsigned
three_same_op(unsigned u, unsigned a, unsigned opc)
{
	static const unsigned char t[4][8] = {
		/* U0 a0 */ { V_MAXNM, V_FMLA, V_ADD, V_MULX, V_CMEQ, V_BAD, V_MAX, V_RECPS },
		/* U0 a1 */ { V_MINNM, V_FMLS, V_SUB, V_BAD, V_BAD, V_BAD, V_MIN, V_RSQRTS },
		/* U1 a0 */ { V_MAXNMP, V_BAD, V_ADDP, V_MUL, V_CMGE, V_ACGE, V_MAXP, V_DIV },
		/* U1 a1 */ { V_MINNMP, V_BAD, V_ABD, V_BAD, V_CMGT, V_ACGT, V_MINP, V_BAD },
	};
	return t[u * 2 + a][opc];
}

static uint16_t
h_binop(struct fpx *cx, unsigned op, uint16_t a, uint16_t b, uint16_t acc)
{
	switch (op) {
	case V_MAXNM: case V_MAXNMP: return h_maxmin(cx, a, b, true, true);
	case V_MINNM: case V_MINNMP: return h_maxmin(cx, a, b, false, true);
	case V_MAX: case V_MAXP:     return h_maxmin(cx, a, b, true, false);
	case V_MIN: case V_MINP:     return h_maxmin(cx, a, b, false, false);
	case V_FMLA:                 return h_muladd(cx, acc, a, b);
	case V_FMLS:                 return h_muladd(cx, acc, a ^ 0x8000, b);
	case V_ADD: case V_ADDP:     return h_arith2(cx, D_ADD, a, b);
	case V_SUB:                  return h_arith2(cx, D_SUB, a, b);
	case V_MUL:                  return h_arith2(cx, D_MUL, a, b);
	case V_DIV:                  return h_arith2(cx, D_DIV, a, b);
	case V_MULX:                 return h_arith2(cx, D_MULX, a, b);
	/* FPRecipStepFused / FPRSqrtStepFused negate op1 before FPProcessNaNs: a NaN op1 comes back with
	 * its sign flipped (u1btest against qemu -cpu max). Numbers take the CPU's FRECPS/FRSQRTS. */
	case V_RECPS: case V_RSQRTS: {
		uint16_t r;
		if (h_nans2(cx, a ^ 0x8000, b, &r)) {
			return r;
		}
		return h_arith2(cx, op == V_RECPS ? D_RECPS : D_RSQRTS, a, b);
	}
	case V_ABD:                  return (uint16_t)(h_arith2(cx, D_SUB, a, b) & 0x7fff);
	case V_CMEQ:                 return h_compare(cx, a, b, false) == 1 ? 0xffff : 0;
	case V_CMGE:                 { unsigned c = h_compare(cx, a, b, true); return (c == 1 || c == 2) ? 0xffff : 0; }
	case V_CMGT:                 return h_compare(cx, a, b, true) == 2 ? 0xffff : 0;
	case V_ACGE:                 { unsigned c = h_compare(cx, a & 0x7fff, b & 0x7fff, true); return (c == 1 || c == 2) ? 0xffff : 0; }
	case V_ACGT:                 return h_compare(cx, a & 0x7fff, b & 0x7fff, true) == 2 ? 0xffff : 0;
	}
	return 0;
}

static bool
emulate_fp16_vector3(arm_neon_saved_state64_t *ns, uint32_t w, bool scalar)
{
	unsigned q = (w >> 30) & 1, u = (w >> 29) & 1, a = (w >> 23) & 1, opc = (w >> 11) & 7;
	unsigned rd = w & 31, rn = (w >> 5) & 31, rm = (w >> 16) & 31;
	unsigned op = three_same_op(u, a, opc);
	if (op == V_BAD) {
		return false;
	}
	bool pairwise = op == V_MAXNMP || op == V_ADDP || op == V_MAXP || op == V_MINNMP || op == V_MINP;
	if (scalar && !(op == V_MULX || op == V_CMEQ || op == V_RECPS || op == V_RSQRTS || op == V_CMGE ||
	    op == V_ACGE || op == V_ABD || op == V_CMGT || op == V_ACGT)) {
		return false;
	}
	unsigned lanes = scalar ? 1 : (q ? 8 : 4);
	uint8_t n[16], m[16], d[16], r[16];
	get_v(ns, rn, n); get_v(ns, rm, m); get_v(ns, rd, d);
	memset(r, 0, 16);
	struct fpx cx = { ns->fpcr, 0 };
	for (unsigned i = 0; i < lanes; i++) {
		uint16_t x, y;
		if (pairwise) {
			const uint8_t *src = i < lanes / 2 ? n : m;
			unsigned j = (i % (lanes / 2)) * 2;
			x = lane_h(src, j); y = lane_h(src, j + 1);
		} else {
			x = lane_h(n, i); y = lane_h(m, i);
		}
		set_lane_h(r, i, h_binop(&cx, op, x, y, lane_h(d, i)));
	}
	if (scalar) {
		put_h(ns, rd, lane_h(r, 0));
	} else {
		put_v(ns, rd, r, q);
	}
	ns->fpsr |= cx.flags;
	return true;
}

static bool
emulate_fp16_element(arm_neon_saved_state64_t *ns, uint32_t w, bool scalar)
{
	unsigned q = (w >> 30) & 1, u = (w >> 29) & 1, opcode = (w >> 12) & 15;
	unsigned rd = w & 31, rn = (w >> 5) & 31, rm = (w >> 16) & 15;
	unsigned index = ((w >> 11) & 1) << 2 | ((w >> 21) & 1) << 1 | ((w >> 20) & 1);
	unsigned op;
	if (scalar && !q) {
		return false;
	}
	if (opcode == 1 && !u)       { op = V_FMLA; }
	else if (opcode == 5 && !u)  { op = V_FMLS; }
	else if (opcode == 9)        { op = u ? V_MULX : V_MUL; }
	else                         { return false; }
	unsigned lanes = scalar ? 1 : (q ? 8 : 4);
	uint8_t n[16], m[16], d[16], r[16];
	get_v(ns, rn, n); get_v(ns, rm, m); get_v(ns, rd, d);
	memset(r, 0, 16);
	struct fpx cx = { ns->fpcr, 0 };
	uint16_t y = lane_h(m, index);
	for (unsigned i = 0; i < lanes; i++) {
		set_lane_h(r, i, h_binop(&cx, op, lane_h(n, i), y, lane_h(d, i)));
	}
	put_v(ns, rd, r, q && !scalar);
	ns->fpsr |= cx.flags;
	return true;
}

static bool
emulate_fp16_misc(arm_neon_saved_state64_t *ns, uint32_t w, bool scalar)
{
	unsigned q = (w >> 30) & 1, u = (w >> 29) & 1, a = (w >> 23) & 1, opcode = (w >> 12) & 31;
	unsigned rd = w & 31, rn = (w >> 5) & 31, key = u << 6 | a << 5 | opcode;
	unsigned lanes = scalar ? 1 : (q ? 8 : 4);
	if (scalar ? (!q || opcode == 0x0f || opcode == 0x18 || opcode == 0x19 || key == (1 << 6 | 1 << 5 | 0x1f)) :
	    key == (0 << 6 | 1 << 5 | 0x1f)) {
		return false;                                   /* no scalar FABS, FNEG, FRINT*, FSQRT; no vector FRECPX */
	}
	uint8_t n[16], r[16];
	get_v(ns, rn, n);
	memset(r, 0, 16);
	struct fpx cx = { ns->fpcr, 0 };
	for (unsigned i = 0; i < lanes; i++) {
		uint16_t x = lane_h(n, i), y;
		unsigned c;
		switch (key) {
		case 0 << 6 | 1 << 5 | 0x0f: y = x & 0x7fff; break;                    /* FABS */
		case 1 << 6 | 1 << 5 | 0x0f: y = x ^ 0x8000; break;                    /* FNEG */
		case 1 << 6 | 1 << 5 | 0x1f: y = h_round(&cx, D_SQRT, x); break;      /* FSQRT */
		case 0 << 6 | 0 << 5 | 0x18: y = h_round(&cx, D_FRINTN, x); break;
		case 0 << 6 | 0 << 5 | 0x19: y = h_round(&cx, D_FRINTM, x); break;
		case 0 << 6 | 1 << 5 | 0x18: y = h_round(&cx, D_FRINTP, x); break;
		case 0 << 6 | 1 << 5 | 0x19: y = h_round(&cx, D_FRINTZ, x); break;
		case 1 << 6 | 0 << 5 | 0x18: y = h_round(&cx, D_FRINTA, x); break;
		case 1 << 6 | 0 << 5 | 0x19: y = h_round(&cx, D_FRINTX, x); break;
		case 1 << 6 | 1 << 5 | 0x19: y = h_round(&cx, D_FRINTI, x); break;
		case 0 << 6 | 0 << 5 | 0x1d: y = h_from_int(&cx, (uint64_t)(int64_t)(int16_t)x, true); break;   /* SCVTF */
		case 1 << 6 | 0 << 5 | 0x1d: y = h_from_int(&cx, x, false); break;                            /* UCVTF */
		case 0 << 6 | 1 << 5 | 0x1b: y = (uint16_t)h_to_int(&cx, x, D_FCVTZS16); break;
		case 1 << 6 | 1 << 5 | 0x1b: y = (uint16_t)h_to_int(&cx, x, D_FCVTZU16); break;
		case 0 << 6 | 1 << 5 | 0x0c: c = h_compare(&cx, x, 0, true); y = c == 2 ? 0xffff : 0; break;               /* FCMGT #0 */
		case 0 << 6 | 1 << 5 | 0x0d: c = h_compare(&cx, x, 0, false); y = c == 1 ? 0xffff : 0; break;              /* FCMEQ #0 */
		case 0 << 6 | 1 << 5 | 0x0e: c = h_compare(&cx, x, 0, true); y = c == 0 ? 0xffff : 0; break;               /* FCMLT #0 */
		case 1 << 6 | 1 << 5 | 0x0c: c = h_compare(&cx, x, 0, true); y = (c == 1 || c == 2) ? 0xffff : 0; break;   /* FCMGE #0 */
		case 1 << 6 | 1 << 5 | 0x0d: c = h_compare(&cx, x, 0, true); y = (c == 0 || c == 1) ? 0xffff : 0; break;   /* FCMLE #0 */
		case 0 << 6 | 0 << 5 | 0x1a: y = (uint16_t)h_to_int_by(&cx, x, D_FRINTN, D_FCVTZS16); break;
		case 1 << 6 | 0 << 5 | 0x1a: y = (uint16_t)h_to_int_by(&cx, x, D_FRINTN, D_FCVTZU16); break;
		case 0 << 6 | 0 << 5 | 0x1b: y = (uint16_t)h_to_int_by(&cx, x, D_FRINTM, D_FCVTZS16); break;
		case 1 << 6 | 0 << 5 | 0x1b: y = (uint16_t)h_to_int_by(&cx, x, D_FRINTM, D_FCVTZU16); break;
		case 0 << 6 | 0 << 5 | 0x1c: y = (uint16_t)h_to_int_by(&cx, x, D_FRINTA, D_FCVTZS16); break;
		case 1 << 6 | 0 << 5 | 0x1c: y = (uint16_t)h_to_int_by(&cx, x, D_FRINTA, D_FCVTZU16); break;
		case 0 << 6 | 1 << 5 | 0x1a: y = (uint16_t)h_to_int_by(&cx, x, D_FRINTP, D_FCVTZS16); break;
		case 1 << 6 | 1 << 5 | 0x1a: y = (uint16_t)h_to_int_by(&cx, x, D_FRINTP, D_FCVTZU16); break;
		case 0 << 6 | 1 << 5 | 0x1d: y = h_recpe(&cx, x); break;
		case 1 << 6 | 1 << 5 | 0x1d: y = h_rsqrte(&cx, x); break;
		case 0 << 6 | 1 << 5 | 0x1f: y = h_recpx(&cx, x); break;
		default: return false;
		}
		set_lane_h(r, i, y);
	}
	put_v(ns, rd, r, q && !scalar);
	ns->fpsr |= cx.flags;
	return true;
}

/* ---- FP16: scalar floating-point data processing (ftype = 11) ---------------------------- */
static uint16_t
h_expand_imm(unsigned imm8)
{
	unsigned sign = imm8 >> 7, b6 = (imm8 >> 6) & 1;
	unsigned exp = ((b6 ^ 1) << 4) | (b6 ? 3u << 2 : 0) | ((imm8 >> 4) & 3);
	return (uint16_t)(sign << 15 | exp << 10 | (imm8 & 15) << 6);
}

static bool
emulate_fp16_scalar(arm_saved_state_t *ss, arm_neon_saved_state64_t *ns, uint32_t w)
{
	unsigned rd = w & 31, rn = (w >> 5) & 31, rm = (w >> 16) & 31;
	uint8_t vn[16], vm[16];
	get_v(ns, rn, vn); get_v(ns, rm, vm);
	uint16_t n = lane_h(vn, 0), m = lane_h(vm, 0);
	struct fpx cx = { ns->fpcr, 0 };
	arm_saved_state64_t *s = saved_state64(ss);

	if ((w & 0xFFE00C00) == 0x1EE00800) {                   /* 2-source */
		unsigned opcode = (w >> 12) & 15;
		uint16_t r;
		switch (opcode) {
		case 0: r = h_arith2(&cx, D_MUL, n, m); break;
		case 1: r = h_arith2(&cx, D_DIV, n, m); break;
		case 2: r = h_arith2(&cx, D_ADD, n, m); break;
		case 3: r = h_arith2(&cx, D_SUB, n, m); break;
		case 4: r = h_maxmin(&cx, n, m, true, false); break;
		case 5: r = h_maxmin(&cx, n, m, false, false); break;
		case 6: r = h_maxmin(&cx, n, m, true, true); break;
		case 7: r = h_maxmin(&cx, n, m, false, true); break;
		case 8: r = h_arith2(&cx, D_MUL, n, m) ^ 0x8000; break;     /* FNMUL = FPNeg(FPMul): the sign flips, NaN or not */
		default: return false;
		}
		put_h(ns, rd, r);
	} else if ((w & 0xFFC00000) == 0x1FC00000) {            /* 3-source: FMADD, FMSUB, FNMADD, FNMSUB */
		unsigned ra = (w >> 10) & 31, o1 = (w >> 21) & 1, o0 = (w >> 15) & 1;
		uint8_t va[16];
		get_v(ns, ra, va);
		uint16_t acc = lane_h(va, 0), op1 = n;
		if (o1 ^ o0) { op1 ^= 0x8000; }                 /* FMSUB (01), FNMADD (10): -n */
		if (o1) { acc ^= 0x8000; }                      /* FNMADD (10), FNMSUB (11): -a */
		put_h(ns, rd, h_muladd(&cx, acc, op1, m));
	} else if ((w & 0xFFE07C00) == 0x1EE04000) {            /* 1-source */
		unsigned opcode = (w >> 15) & 63;
		uint16_t r;
		switch (opcode) {
		case 0x00: r = n; break;                        /* FMOV */
		case 0x01: r = n & 0x7fff; break;               /* FABS */
		case 0x02: r = n ^ 0x8000; break;               /* FNEG */
		case 0x03: r = h_round(&cx, D_SQRT, n); break;
		case 0x08: r = h_round(&cx, D_FRINTN, n); break;
		case 0x09: r = h_round(&cx, D_FRINTP, n); break;
		case 0x0a: r = h_round(&cx, D_FRINTM, n); break;
		case 0x0b: r = h_round(&cx, D_FRINTZ, n); break;
		case 0x0c: r = h_round(&cx, D_FRINTA, n); break;
		case 0x0e: r = h_round(&cx, D_FRINTX, n); break;
		case 0x0f: r = h_round(&cx, D_FRINTI, n); break;
		default: return false;
		}
		put_h(ns, rd, r);
	} else if ((w & 0xFFE0FC07) == 0x1EE02000 || (w & 0xFFE0FC07) == 0x1EE02010 ||
	    (w & 0xFFE0FC1F) == 0x1EE02008 || (w & 0xFFE0FC1F) == 0x1EE02018) {   /* FCMP(E) Hn, Hm|#0 */
		bool zero = (w >> 3) & 1, e = (w >> 4) & 1;
		unsigned c = h_compare(&cx, n, zero ? 0 : m, e);
		s->cpsr = (s->cpsr & 0x0fffffff) | nzcv_of[c];
	} else if ((w & 0xFFE01FE0) == 0x1EE01000) {            /* FMOV Hd, #imm */
		put_h(ns, rd, h_expand_imm((w >> 13) & 0xff));
	} else if ((w & 0xFFE00C00) == 0x1EE00C00) {            /* FCSEL */
		put_h(ns, rd, cond_holds(s->cpsr, (w >> 12) & 15) ? n : m);
	} else if ((w & 0xFFE00C00) == 0x1EE00400) {            /* FCCMP, FCCMPE */
		if (cond_holds(s->cpsr, (w >> 12) & 15)) {
			s->cpsr = (s->cpsr & 0x0fffffff) | nzcv_of[h_compare(&cx, n, m, (w >> 4) & 1)];
		} else {
			s->cpsr = (s->cpsr & 0x0fffffff) | (w & 15) << 28;
		}
	} else if ((w & 0x7FFFFC00) == 0x1EE20000 || (w & 0x7FFFFC00) == 0x1EE30000 ||
	    (w & 0x7FFFFC00) == 0x1EE60000 || (w & 0x7FFFFC00) == 0x1EE70000 ||
	    (w & 0x7FFFFC00) == 0x1EF80000 || (w & 0x7FFFFC00) == 0x1EF90000) {   /* int <-> half */
		unsigned sf = w >> 31, rmode = (w >> 19) & 3, opcode = (w >> 16) & 7;
		uint64_t x = xreg(ss, rn);
		if (rmode == 0 && opcode == 2) {                /* SCVTF Hd, Wn|Xn */
			put_h(ns, rd, h_from_int(&cx, sf ? x : (uint64_t)(int64_t)(int32_t)x, true));
		} else if (rmode == 0 && opcode == 3) {         /* UCVTF */
			put_h(ns, rd, h_from_int(&cx, sf ? x : (x & 0xffffffffULL), false));
		} else if (rmode == 3 && opcode <= 1) {         /* FCVTZS, FCVTZU Wd|Xd, Hn */
			uint64_t v = h_to_int(&cx, n, opcode == 0 ? (sf ? D_FCVTZS : D_FCVTZS32) : (sf ? D_FCVTZU : D_FCVTZU32));
			set_xreg(ss, rd, sf ? v : (v & 0xffffffffULL));
		} else if (rmode == 0 && opcode == 6) {         /* FMOV Wd|Xd, Hn */
			set_xreg(ss, rd, n);
		} else if (rmode == 0 && opcode == 7) {         /* FMOV Hd, Wn|Xn */
			put_h(ns, rd, (uint16_t)x);
		} else {
			return false;
		}
	} else if ((w & 0x7FE2FC00) == 0x1EE00000 && (((w >> 19) & 3) == 0 || !((w >> 18) & 1))) {
		/* FCVT{N,P,M,Z}{S,U} (opcode 0, 1) and FCVTA{S,U} (rmode 0, opcode 4, 5) Wd|Xd, Hn */
		static const uint32_t by[4] = { D_FRINTN, D_FRINTP, D_FRINTM, D_FRINTZ };
		unsigned sf = w >> 31, u = (w >> 16) & 1;
		uint64_t v = h_to_int_by(&cx, n, (w >> 18) & 1 ? D_FRINTA : by[(w >> 19) & 3],
		    u ? (sf ? D_FCVTZU : D_FCVTZU32) : (sf ? D_FCVTZS : D_FCVTZS32));
		set_xreg(ss, rd, sf ? v : (v & 0xffffffffULL));
	} else if (((w & 0x7FFE0000) == 0x1EC20000 || (w & 0x7FFE0000) == 0x1ED80000) && ((w >> 31) || ((w >> 15) & 1))) {
		/* fixed point <-> half, 64 - scale fraction bits */
		unsigned sf = w >> 31, u = (w >> 16) & 1, fbits = 64 - ((w >> 10) & 63);
		uint64_t x = xreg(ss, rn);
		if ((w & 0x7FFE0000) == 0x1EC20000) {           /* SCVTF, UCVTF Hd, Wn|Xn, #fbits */
			put_h(ns, rd, h_from_fixed(&cx, sf ? x : u ? (x & 0xffffffffULL) : (uint64_t)(int64_t)(int32_t)x, !u, fbits));
		} else {                                        /* FCVTZS, FCVTZU Wd|Xd, Hn, #fbits */
			uint64_t v = h_to_fixed(&cx, n, u ? (sf ? D_FCVTZU : D_FCVTZU32) : (sf ? D_FCVTZS : D_FCVTZS32), fbits);
			set_xreg(ss, rd, sf ? v : (v & 0xffffffffULL));
		}
	} else {
		return false;
	}
	ns->fpsr |= cx.flags;
	return true;
}

/* ---- FP16: scalar pairwise, across lanes, fixed point (vector, scalar), FMOV (vector, immediate) ---- */
static bool
emulate_fp16_more(arm_neon_saved_state64_t *ns, uint32_t w)
{
	unsigned q = (w >> 30) & 1, u = (w >> 29) & 1, rd = w & 31, rn = (w >> 5) & 31;
	struct fpx cx = { ns->fpcr, 0 };
	uint8_t n[16], r[16];
	get_v(ns, rn, n);
	memset(r, 0, 16);
	if ((w & 0x9F7F0C00) == 0x0E300800 && !(u)) {           /* across lanes, vector */
		unsigned a = (w >> 23) & 1, opcode = (w >> 12) & 15, op;
		if (opcode == 0xc)      { op = a ? V_MINNM : V_MAXNM; }
		else if (opcode == 0xf) { op = a ? V_MIN : V_MAX; }
		else                    { return false; }
		uint16_t v[8];
		unsigned lanes = q ? 8 : 4;
		for (unsigned i = 0; i < lanes; i++) {
			v[i] = lane_h(n, i);
		}
		for (; lanes > 1; lanes /= 2) {                 /* the lower half against the upper half */
			for (unsigned i = 0; i < lanes / 2; i++) {
				v[i] = h_binop(&cx, op, v[2 * i], v[2 * i + 1], 0);
			}
		}
		put_h(ns, rd, v[0]);
	} else if ((w & 0xFF7F0C00) == 0x5E300800) {            /* scalar pairwise: Hd, Vn.2H */
		unsigned a = (w >> 23) & 1, opcode = (w >> 12) & 15, op;
		if (opcode == 0xc)            { op = a ? V_MINNM : V_MAXNM; }
		else if (opcode == 0xd && !a) { op = V_ADD; }
		else if (opcode == 0xf)       { op = a ? V_MIN : V_MAX; }
		else                          { return false; }
		put_h(ns, rd, h_binop(&cx, op, lane_h(n, 0), lane_h(n, 1), 0));
	} else if ((w & 0x8FF0FC00) == 0x0F10E400 || (w & 0x8FF0FC00) == 0x0F10FC00) {  /* SCVTF ..., FCVTZU #fbits */
		bool scalar = (w >> 28) & 1, to_int = (w & 0xFC00) == 0xFC00;
		unsigned fbits = 32 - ((w >> 16) & 31), lanes = scalar ? 1 : (q ? 8 : 4);
		if (scalar && !q) {
			return false;
		}
		for (unsigned i = 0; i < lanes; i++) {
			uint16_t x = lane_h(n, i);
			set_lane_h(r, i, to_int ? (uint16_t)h_to_fixed(&cx, x, u ? D_FCVTZU16 : D_FCVTZS16, fbits) :
			    h_from_fixed(&cx, u ? x : (uint64_t)(int64_t)(int16_t)x, !u, fbits));
		}
		put_v(ns, rd, r, q && !scalar);
	} else if ((w & 0xBFF8FC00) == 0x0F00FC00) {            /* FMOV Vd.4H|8H, #imm */
		uint16_t v = h_expand_imm(((w >> 16) & 7) << 5 | ((w >> 5) & 31));
		for (unsigned i = 0; i < 8; i++) {
			set_lane_h(r, i, v);
		}
		put_v(ns, rd, r, q);
	} else {
		return false;
	}
	ns->fpsr |= cx.flags;
	return true;
}

/* ---- FEAT_RDM: SQRDMLAH, SQRDMLSH (vector, scalar, by element) ------------------------------- */
static bool
emulate_rdm(arm_neon_saved_state64_t *ns, uint32_t w)
{
	bool scalar = (w >> 28) & 1, elem = (w >> 24) & 1, sub = (w >> (elem ? 13 : 11)) & 1;
	unsigned q = (w >> 30) & 1, size = (w >> 22) & 3, rd = w & 31, rn = (w >> 5) & 31, rm = (w >> 16) & 31;
	if ((size != 1 && size != 2) || (scalar && !q)) {
		return false;
	}
	unsigned bytes = 1u << size, bits = 8 * bytes, lanes = scalar ? 1 : (q ? 16 : 8) / bytes, index = 0;
	if (elem) {
		unsigned h = (w >> 11) & 1, l = (w >> 21) & 1, m = (w >> 20) & 1;
		index = size == 1 ? h << 2 | l << 1 | m : h << 1 | l;
		rm = size == 1 ? rm & 15 : rm;
	}
	uint8_t n[16], m[16], d[16], r[16];
	get_v(ns, rn, n); get_v(ns, rm, m); get_v(ns, rd, d);
	memset(r, 0, 16);
	int64_t top = (1LL << (bits - 1)) - 1;
	for (unsigned i = 0; i < lanes; i++) {
		int64_t x = (int64_t)(lane(n, i, bytes) << (64 - bits)) >> (64 - bits);
		int64_t y = (int64_t)(lane(m, elem ? index : i, bytes) << (64 - bits)) >> (64 - bits);
		int64_t a = (int64_t)(lane(d, i, bytes) << (64 - bits)) >> (64 - bits);
		/* (a << bits) + 2xy + (1 << (bits - 1)), all halved so that it fits into 64 bits */
		int64_t v = a * (1LL << (bits - 1)) + (sub ? -(x * y) : x * y) + (1LL << (bits - 2));
		v >>= bits - 1;
		if (v > top || v < -top - 1) {
			v = v > 0 ? top : -top - 1;
			ns->fpsr |= A72_FPSR_QC;
		}
		set_lane(r, i, bytes, (uint64_t)v);
	}
	put_v(ns, rd, r, q && !scalar);
	return true;
}

/* ---- FEAT_FRINTTS: FRINT32Z, FRINT32X, FRINT64Z, FRINT64X (S and D; scalar and vector) ---------- */
static uint64_t
frint_n(struct fpx *cx, uint64_t x, unsigned bytes, bool to64, bool toward_zero)
{
	uint32_t f = 0, g = 0, fpcr = cx->fpcr & ~A72_FPCR_AHP;
	uint64_t d = bytes == 4 ? a72_dop(D_S2D, x, 0, 0, fpcr, &f) : x;
	uint64_t r = a72_dop(toward_zero ? D_FRINTZ : D_FRINTI, d, 0, 0, fpcr, &g);
	uint64_t limit = (uint64_t)(1023 + (to64 ? 63 : 31)) << 52, mag = r & ~(1ULL << 63);
	f = (f | g) & A72_FPSR_FLAGS;
	if (mag > limit || (mag == limit && !(r >> 63))) {      /* infinities and NaNs too */
		f = (f & ~A72_FPSR_IXC) | A72_FPSR_IOC;
		r = limit | 1ULL << 63;
	} else if (r != d && !(f & 0x80)) {                     /* 0x80: a denormal flushed to zero (FPCR.FZ) */
		f |= A72_FPSR_IXC;
	}
	cx->flags |= f;
	return bytes == 4 ? (a72_dop(D_D2S, r, 0, 0, 0, &g) & 0xffffffffULL) : r;
}

static bool
emulate_frint_n(arm_neon_saved_state64_t *ns, uint32_t w, bool scalar)
{
	unsigned q = (w >> 30) & 1, sz = (w >> 22) & 1, rd = w & 31, rn = (w >> 5) & 31, bytes = sz ? 8 : 4;
	bool to64 = (w >> (scalar ? 16 : 12)) & 1, exact = (w >> (scalar ? 15 : 29)) & 1;
	unsigned lanes = scalar ? 1 : (q ? 16 : 8) / bytes;
	uint8_t n[16], r[16];
	if (!scalar && sz && !q) {
		return false;
	}
	get_v(ns, rn, n);
	memset(r, 0, 16);
	struct fpx cx = { ns->fpcr, 0 };
	for (unsigned i = 0; i < lanes; i++) {
		set_lane(r, i, bytes, frint_n(&cx, lane(n, i, bytes), bytes, to64, !exact));
	}
	put_v(ns, rd, r, q && !scalar);
	ns->fpsr |= cx.flags;
	return true;
}

/* ---- FEAT_FlagM, FEAT_FlagM2 ----------------------------------------------------------------- */
static bool
emulate_flags(arm_saved_state_t *ss, uint32_t w)
{
	arm_saved_state64_t *st = saved_state64(ss);
	uint32_t f = st->cpsr >> 28, n = f >> 3 & 1, z = f >> 2 & 1, c = f >> 1 & 1, v = f & 1;
	if (w == 0xD500401F) {                                  /* CFINV */
		c = !c;
	} else if (w == 0xD500403F) {                           /* XAFLAG */
		uint32_t oz = z, oc = c;
		n = !oc && !oz; z = oz && oc; c = oc || oz; v = !oc && oz;
	} else if (w == 0xD500405F) {                           /* AXFLAG */
		z = z || v; c = c && !v; n = 0; v = 0;
	} else if ((w & 0xFFE07C10) == 0xBA000400) {            /* RMIF Xn, #shift, #mask */
		uint64_t x = xreg(ss, (w >> 5) & 31);
		unsigned by = (w >> 15) & 63, mask = w & 15;
		x = by ? x >> by | x << (64 - by) : x;
		f = (f & ~mask) | ((uint32_t)x & mask);
		n = f >> 3 & 1; z = f >> 2 & 1; c = f >> 1 & 1; v = f & 1;
	} else if ((w & 0xFFFFBC1F) == 0x3A00080D) {            /* SETF8, SETF16 Wn */
		uint64_t x = xreg(ss, (w >> 5) & 31);
		unsigned msb = (w >> 14) & 1 ? 15 : 7;
		n = x >> msb & 1; z = (x & ((2ULL << msb) - 1)) == 0; v = (x >> (msb + 1) & 1) ^ n;
	} else {
		return false;
	}
	st->cpsr = (st->cpsr & 0x0fffffff) | (n << 3 | z << 2 | c << 1 | v) << 28;
	return true;
}

/* ---- dispatch ------------------------------------------------------------------------------ */
/* One AES, SHA or PMULL instruction, without going on in the program: a72_run.c does that. */
bool
a72_crypto_one(arm_neon_saved_state64_t *ns, uint32_t w)
{
	if ((w & 0xFFFFCC00) == 0x4E284800) {                   /* AESE, AESD, AESMC, AESIMC */
		uint8_t d[16], n[16];
		unsigned op = (w >> 12) & 3, rd = w & 31, rn = (w >> 5) & 31;
		get_v(ns, rd, d); get_v(ns, rn, n);
		aes_op(op, d, n);
		put_v(ns, rd, d, true);
		return true;
	}
	if ((w & 0xFFFFCC00) == 0x5E280800 ||                   /* SHA1H, SHA1SU1, SHA256SU0 */
	    (w & 0xFFE08C00) == 0x5E000000) {                   /* SHA1C/P/M/SU0, SHA256H/H2/SU1 */
		return emulate_sha(ns, w);
	}
	if ((w & 0xBFE0FC00) == 0x0EE0E000) {                   /* PMULL, PMULL2 Vd.1Q */
		emulate_pmull64(ns, w);
		return true;
	}
	return false;
}

bool
a72_ext_emulate(arm_saved_state_t *ss, uint32_t w)
{
	if (emulate_flags(ss, w)) {
		return true;
	}
	arm_neon_saved_state64_t *ns = neon();
	if (ns == NULL) {
		return false;
	}
	if (a72_crypto_one(ns, w)) {
		a72_ext_counts[0]++;
		a72_run(ss, ns);                                /* and what follows it */
		return true;
	}
	if ((w & 0xBF20E400) == 0x2E00C400) {                   /* FCMLA (vector) */
		bool ok = emulate_fcmla(ns, w, false);
		a72_ext_counts[2] += ok;
		return ok;
	}
	if ((w & 0xBF009400) == 0x2F001000) {                   /* FCMLA (by element) */
		bool ok = emulate_fcmla(ns, w, true);
		a72_ext_counts[2] += ok;
		return ok;
	}
	if ((w & 0xAF20F400) == 0x2E008400 || (w & 0xAF00D400) == 0x2F00D000) {   /* SQRDMLAH, SQRDMLSH */
		return emulate_rdm(ns, w);
	}
	if ((w & 0xFFBE7C00) == 0x1E284000) {                   /* FRINT32Z/X, FRINT64Z/X, scalar */
		return emulate_frint_n(ns, w, true);
	}
	if ((w & 0x9FBFEC00) == 0x0E21E800) {                   /* the same, vector */
		return emulate_frint_n(ns, w, false);
	}
	bool ok = false;
	if ((w & 0x9F60C400) == 0x0E400400) {                   /* FP16 three-same, vector */
		ok = emulate_fp16_vector3(ns, w, false);
	} else if ((w & 0xDF60C400) == 0x5E400400) {            /* FP16 three-same, scalar */
		ok = emulate_fp16_vector3(ns, w, true);
	} else if ((w & 0x9FC00400) == 0x0F000000) {            /* FP16 by element */
		ok = emulate_fp16_element(ns, w, false);
	} else if ((w & 0xDFC00400) == 0x5F000000) {            /* the same, scalar */
		ok = emulate_fp16_element(ns, w, true);
	} else if ((w & 0x9F7E0C00) == 0x0E780800) {            /* FP16 two-register misc */
		ok = emulate_fp16_misc(ns, w, false);
	} else if ((w & 0xDF7E0C00) == 0x5E780800) {            /* the same, scalar */
		ok = emulate_fp16_misc(ns, w, true);
	} else if ((w & 0x7F200000) == 0x1E200000 && ((w >> 22) & 3) == 3) {   /* FP data processing, ftype 11 */
		ok = emulate_fp16_scalar(ss, ns, w);
	} else if ((w & 0x7FE00000) == 0x1EC00000) {            /* fixed point, ftype 11 */
		ok = emulate_fp16_scalar(ss, ns, w);
	} else if ((w & 0xFF000000) == 0x1F000000 && ((w >> 22) & 3) == 3) {   /* FP 3-source, ftype 11 */
		ok = emulate_fp16_scalar(ss, ns, w);
	}
	ok = ok || emulate_fp16_more(ns, w);
	a72_ext_counts[1] += ok;
	return ok;
}

/* The first 64 distinct instruction words no emulator handled, with pid and pc, for diagnosis. */
void
a72_log_unemulated(uint32_t w, uint64_t pc)
{
	static uint32_t seen[64];
	static unsigned nseen;
	a72_ext_counts[3]++;
	for (unsigned i = 0; i < nseen; i++) {
		if (seen[i] == w) {
			return;
		}
	}
	if (nseen < 64) {
		seen[nseen++] = w;
		printf("a72: unemulated EL0 instruction %08x at 0x%llx (pid %d)\n", w, pc, proc_selfpid());
	}
}
#endif /* BCM2711 */
