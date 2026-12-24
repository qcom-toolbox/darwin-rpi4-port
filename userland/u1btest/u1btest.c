// SPDX-License-Identifier: BSD-2-Clause
// M12 U1b: reference test for the kernel's emulation of AES, SHA, PMULL, FP16 arithmetic, FCMLA and FCADD.
// Run it on a CPU that has these instructions (QEMU virt -cpu max: the reference) and on the
// Cortex-A72 model (raspi4b: the kernel emulates them); every line must be identical.
// Each test: 1500 iterations of random/special inputs in v0 (accumulator), v1, v2 and x9, all four
// rounding modes, FPCR.DN on every third group; the hash covers the result register, x10 (integer
// results, NZCV), and the FPSR flags (QC included). Static, raw syscalls, no libSystem.
#include <stdint.h>

#ifdef __linux__
/* The same test as a static Linux ELF, for the reference run under qemu-aarch64 -cpu max (user
 * mode): Linux syscall numbers (write 64, exit 93) in x8, svc #0. */
static long sys3(long n, long a, long b, long c)
{
	register long x8 __asm__("x8") = n == 4 ? 64 : 93, x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c;
	__asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory", "cc");
	return x0;
}
#else
static long sys3(long n, long a, long b, long c)
{
	register long x16 __asm__("x16") = n, x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c;
	__asm__ volatile("svc #0x80" : "+r"(x0) : "r"(x16), "r"(x1), "r"(x2) : "memory", "cc");
	return x0;
}
#endif
static void say(const char *s) { long n = 0; while (s[n]) n++; sys3(4, 1, (long)s, n); }
static void hex(uint64_t v)
{
	char b[17];
	for (int i = 15; i >= 0; i--) { b[i] = "0123456789abcdef"[v & 15]; v >>= 4; }
	b[16] = 0;
	say(b);
}

static uint64_t rng = 0x9e3779b97f4a7c15ULL;
static uint64_t next(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

static const uint16_t special[] = {
	0x0000, 0x8000, 0x3c00, 0xbc00, 0x7c00, 0xfc00, 0x7e00, 0xfe00, 0x7d00, 0xfd55, 0x7c01,
	0x0001, 0x8001, 0x03ff, 0x83ff, 0x0400, 0x7bff, 0xfbff, 0x3555, 0x4900, 0x5640, 0xc0a0,
	0x3800, 0x4000, 0x4200, 0xb800, 0x6400, 0x1000, 0x3bff, 0x3c01,
};
static uint16_t half(void)
{
	uint64_t r = next();
	return (r % 3 == 0) ? special[(r >> 8) % (sizeof special / sizeof special[0])] : (uint16_t)(r >> 16);
}
static void fill(uint8_t *v)
{
	for (int i = 0; i < 8; i++) { uint16_t h = half(); v[2 * i] = (uint8_t)h; v[2 * i + 1] = (uint8_t)(h >> 8); }
}

static uint8_t D[16], A[16], B[16];
static uint64_t X[2];

#define U1B_STR2(x) #x
#define U1B_STR(x) U1B_STR2(x)
typedef void (*tfn)(void);
#define T(name, insn)                                                                           \
	static void name(void) {                                                                \
		__asm__ volatile("ldr q0, [%0]\n ldr q1, [%1]\n ldr q2, [%2]\n ldr x9, [%3]\n"  \
		    "mov x10, #0\n" insn "\n str q0, [%0]\n str x10, [%3, #8]"                   \
		    :: "r"(D), "r"(A), "r"(B), "r"(X)                                           \
		    : "v0", "v1", "v2", "x9", "x10", "memory", "cc");                           \
	}

T(t_aese, "aese v0.16b, v1.16b")
T(t_aesd, "aesd v0.16b, v1.16b")
T(t_aesmc, "aesmc v0.16b, v1.16b")
T(t_aesimc, "aesimc v0.16b, v1.16b")
T(t_vfadd, "fadd v0.8h, v1.8h, v2.8h")
T(t_vfadd4, "fadd v0.4h, v1.4h, v2.4h")
T(t_vfsub, "fsub v0.8h, v1.8h, v2.8h")
T(t_vfmul, "fmul v0.8h, v1.8h, v2.8h")
T(t_vfdiv, "fdiv v0.8h, v1.8h, v2.8h")
T(t_vfmla, "fmla v0.8h, v1.8h, v2.8h")
T(t_vfmls, "fmls v0.8h, v1.8h, v2.8h")
T(t_vfmax, "fmax v0.8h, v1.8h, v2.8h")
T(t_vfmin, "fmin v0.8h, v1.8h, v2.8h")
T(t_vfmaxnm, "fmaxnm v0.8h, v1.8h, v2.8h")
T(t_vfminnm, "fminnm v0.8h, v1.8h, v2.8h")
T(t_vfabd, "fabd v0.8h, v1.8h, v2.8h")
T(t_vfmulx, "fmulx v0.8h, v1.8h, v2.8h")
T(t_vfaddp, "faddp v0.8h, v1.8h, v2.8h")
T(t_vfmaxp, "fmaxp v0.8h, v1.8h, v2.8h")
T(t_vfminp, "fminp v0.4h, v1.4h, v2.4h")
T(t_vfmaxnmp, "fmaxnmp v0.8h, v1.8h, v2.8h")
T(t_vfminnmp, "fminnmp v0.8h, v1.8h, v2.8h")
T(t_vfcmeq, "fcmeq v0.8h, v1.8h, v2.8h")
T(t_vfcmge, "fcmge v0.8h, v1.8h, v2.8h")
T(t_vfcmgt, "fcmgt v0.8h, v1.8h, v2.8h")
T(t_vfacge, "facge v0.8h, v1.8h, v2.8h")
T(t_vfacgt, "facgt v0.8h, v1.8h, v2.8h")
T(t_vfrecps, "frecps v0.8h, v1.8h, v2.8h")
T(t_vfrsqrts, "frsqrts v0.8h, v1.8h, v2.8h")
T(t_efmla, "fmla v0.8h, v1.8h, v2.h[5]")
T(t_efmls, "fmls v0.8h, v1.8h, v2.h[2]")
T(t_efmul, "fmul v0.8h, v1.8h, v2.h[7]")
T(t_efmulx, "fmulx v0.4h, v1.4h, v2.h[1]")
T(t_mfabs, "fabs v0.8h, v1.8h")
T(t_mfneg, "fneg v0.8h, v1.8h")
T(t_mfsqrt, "fsqrt v0.8h, v1.8h")
T(t_mfrintn, "frintn v0.8h, v1.8h")
T(t_mfrintm, "frintm v0.8h, v1.8h")
T(t_mfrintp, "frintp v0.8h, v1.8h")
T(t_mfrintz, "frintz v0.8h, v1.8h")
T(t_mfrinta, "frinta v0.8h, v1.8h")
T(t_mfrintx, "frintx v0.8h, v1.8h")
T(t_mfrinti, "frinti v0.8h, v1.8h")
T(t_mscvtf, "scvtf v0.8h, v1.8h")
T(t_mucvtf, "ucvtf v0.8h, v1.8h")
T(t_mfcvtzs, "fcvtzs v0.8h, v1.8h")
T(t_mfcvtzu, "fcvtzu v0.8h, v1.8h")
T(t_mfcmgt0, "fcmgt v0.8h, v1.8h, #0.0")
T(t_mfcmeq0, "fcmeq v0.8h, v1.8h, #0.0")
T(t_mfcmlt0, "fcmlt v0.8h, v1.8h, #0.0")
T(t_mfcmge0, "fcmge v0.8h, v1.8h, #0.0")
T(t_mfcmle0, "fcmle v0.8h, v1.8h, #0.0")
T(t_sfabd, "fabd h0, h1, h2")
T(t_sfmulx, "fmulx h0, h1, h2")
T(t_sfcmeq, "fcmeq h0, h1, h2")
T(t_sfcmge, "fcmge h0, h1, h2")
T(t_sfcmgt, "fcmgt h0, h1, h2")
T(t_sfacge, "facge h0, h1, h2")
T(t_sfacgt, "facgt h0, h1, h2")
T(t_sfrecps, "frecps h0, h1, h2")
T(t_sfrsqrts, "frsqrts h0, h1, h2")
T(t_fadd, "fadd h0, h1, h2")
T(t_fsub, "fsub h0, h1, h2")
T(t_fmul, "fmul h0, h1, h2")
T(t_fdiv, "fdiv h0, h1, h2")
T(t_fmax, "fmax h0, h1, h2")
T(t_fmin, "fmin h0, h1, h2")
T(t_fmaxnm, "fmaxnm h0, h1, h2")
T(t_fminnm, "fminnm h0, h1, h2")
T(t_fnmul, "fnmul h0, h1, h2")
T(t_fmadd, "fmadd h0, h1, h2, h0")
T(t_fmsub, "fmsub h0, h1, h2, h0")
T(t_fnmadd, "fnmadd h0, h1, h2, h0")
T(t_fnmsub, "fnmsub h0, h1, h2, h0")
T(t_fabs, "fabs h0, h1")
T(t_fneg, "fneg h0, h1")
T(t_fsqrt, "fsqrt h0, h1")
T(t_frintn, "frintn h0, h1")
T(t_frintp, "frintp h0, h1")
T(t_frintm, "frintm h0, h1")
T(t_frintz, "frintz h0, h1")
T(t_frinta, "frinta h0, h1")
T(t_frintx, "frintx h0, h1")
T(t_frinti, "frinti h0, h1")
T(t_fmovi, "fmov h0, #1.5\n fmov h1, #-0.125\n fadd h0, h0, h1")
T(t_fcmp, "fcmp h1, h2\n mrs x10, nzcv")
T(t_fcmpe, "fcmpe h1, h2\n mrs x10, nzcv")
T(t_fcmp0, "fcmp h1, #0.0\n mrs x10, nzcv")
T(t_fcmpe0, "fcmpe h1, #0.0\n mrs x10, nzcv")
T(t_fcsel, "cmp x9, #0\n fcsel h0, h1, h2, lt")
T(t_fccmp, "cmp x9, #0\n fccmp h1, h2, #5, ge\n mrs x10, nzcv")
T(t_fccmpe, "cmp x9, #0\n fccmpe h1, h2, #9, lt\n mrs x10, nzcv")
T(t_scvtfw, "scvtf h0, w9")
T(t_scvtfx, "scvtf h0, x9")
T(t_ucvtfw, "ucvtf h0, w9")
T(t_ucvtfx, "ucvtf h0, x9")
T(t_fcvtzsw, "fcvtzs w10, h1")
T(t_fcvtzsx, "fcvtzs x10, h1")
T(t_fcvtzuw, "fcvtzu w10, h1")
T(t_fcvtzux, "fcvtzu x10, h1")
T(t_fmovwh, "fmov w10, h1")
T(t_fmovhw, "fmov h0, w9")
T(t_fcmla0, "fcmla v0.8h, v1.8h, v2.8h, #0")
T(t_fcmla90, "fcmla v0.8h, v1.8h, v2.8h, #90")
T(t_fcmla180, "fcmla v0.4h, v1.4h, v2.4h, #180")
T(t_fcmla270, "fcmla v0.8h, v1.8h, v2.8h, #270")
T(t_fcmlas0, "fcmla v0.4s, v1.4s, v2.4s, #0")
T(t_fcmlas90, "fcmla v0.4s, v1.4s, v2.4s, #90")
T(t_fcmlas180, "fcmla v0.2s, v1.2s, v2.2s, #180")
T(t_fcmlad270, "fcmla v0.2d, v1.2d, v2.2d, #270")
T(t_fcadd90, "fcadd v0.8h, v1.8h, v2.8h, #90")
T(t_fcadd270, "fcadd v0.4h, v1.4h, v2.4h, #270")
T(t_fcadds90, "fcadd v0.4s, v1.4s, v2.4s, #90")
T(t_sha1c, "sha1c q0, s1, v2.4s")
T(t_sha1p, "sha1p q0, s1, v2.4s")
T(t_sha1m, "sha1m q0, s1, v2.4s")
T(t_sha1h, "sha1h s0, s1")
T(t_sha1su0, "sha1su0 v0.4s, v1.4s, v2.4s")
T(t_sha1su1, "sha1su1 v0.4s, v1.4s")
T(t_sha256h, "sha256h q0, q1, v2.4s")
T(t_sha256h2, "sha256h2 q0, q1, v2.4s")
T(t_sha256su0, "sha256su0 v0.4s, v1.4s")
T(t_sha256su1, "sha256su1 v0.4s, v1.4s, v2.4s")
T(t_pmull, "pmull v0.1q, v1.1d, v2.1d")
T(t_pmull2, "pmull2 v0.1q, v1.2d, v2.2d")

// M13 (xnu/patches/0014): the groups tools/dsc_gaps.py found
T(x_sefmla, "fmla h0, h1, v2.h[3]")
T(x_sefmls, "fmls h0, h1, v2.h[6]")
T(x_sefmul, "fmul h0, h1, v2.h[7]")
T(x_sefmulx, "fmulx h0, h1, v2.h[0]")
T(x_pfaddp, "faddp h0, v1.2h")
T(x_pfmaxnmp, "fmaxnmp h0, v1.2h")
T(x_pfmaxp, "fmaxp h0, v1.2h")
T(x_pfminnmp, "fminnmp h0, v1.2h")
T(x_pfminp, "fminp h0, v1.2h")
T(x_fmaxnmv, "fmaxnmv h0, v1.8h")
T(x_fmaxv, "fmaxv h0, v1.8h")
T(x_fminnmv, "fminnmv h0, v1.4h")
T(x_fminv, "fminv h0, v1.8h")
T(x_vfcvtns, "fcvtns v0.8h, v1.8h")
T(x_sfcvtns, "fcvtns h0, h1")
T(x_rfcvtnsw, "fcvtns w10, h1")
T(x_rfcvtnsx, "fcvtns x10, h1")
T(x_vfcvtnu, "fcvtnu v0.8h, v1.8h")
T(x_sfcvtnu, "fcvtnu h0, h1")
T(x_rfcvtnuw, "fcvtnu w10, h1")
T(x_rfcvtnux, "fcvtnu x10, h1")
T(x_vfcvtms, "fcvtms v0.8h, v1.8h")
T(x_sfcvtms, "fcvtms h0, h1")
T(x_rfcvtmsw, "fcvtms w10, h1")
T(x_rfcvtmsx, "fcvtms x10, h1")
T(x_vfcvtmu, "fcvtmu v0.8h, v1.8h")
T(x_sfcvtmu, "fcvtmu h0, h1")
T(x_rfcvtmuw, "fcvtmu w10, h1")
T(x_rfcvtmux, "fcvtmu x10, h1")
T(x_vfcvtas, "fcvtas v0.8h, v1.8h")
T(x_sfcvtas, "fcvtas h0, h1")
T(x_rfcvtasw, "fcvtas w10, h1")
T(x_rfcvtasx, "fcvtas x10, h1")
T(x_vfcvtau, "fcvtau v0.8h, v1.8h")
T(x_sfcvtau, "fcvtau h0, h1")
T(x_rfcvtauw, "fcvtau w10, h1")
T(x_rfcvtaux, "fcvtau x10, h1")
T(x_vfcvtps, "fcvtps v0.8h, v1.8h")
T(x_sfcvtps, "fcvtps h0, h1")
T(x_rfcvtpsw, "fcvtps w10, h1")
T(x_rfcvtpsx, "fcvtps x10, h1")
T(x_vfcvtpu, "fcvtpu v0.8h, v1.8h")
T(x_sfcvtpu, "fcvtpu h0, h1")
T(x_rfcvtpuw, "fcvtpu w10, h1")
T(x_rfcvtpux, "fcvtpu x10, h1")
T(x_vfrecpe, "frecpe v0.8h, v1.8h")
T(x_sfrecpe, "frecpe h0, h1")
T(x_vfrsqrte, "frsqrte v0.8h, v1.8h")
T(x_sfrsqrte, "frsqrte h0, h1")
T(x_sfrecpx, "frecpx h0, h1")
T(x_sscvtf, "scvtf h0, h1")
T(x_sucvtf, "ucvtf h0, h1")
T(x_sfcvtzs, "fcvtzs h0, h1")
T(x_sfcvtzu, "fcvtzu h0, h1")
T(x_sfcmeq0, "fcmeq h0, h1, #0.0")
T(x_sfcmge0, "fcmge h0, h1, #0.0")
T(x_sfcmgt0, "fcmgt h0, h1, #0.0")
T(x_sfcmle0, "fcmle h0, h1, #0.0")
T(x_sfcmlt0, "fcmlt h0, h1, #0.0")
T(x_scvtfw1, "scvtf h0, w9, #1")
T(x_ucvtfw1, "ucvtf h0, w9, #1")
T(x_fcvtzsw1, "fcvtzs w10, h1, #1")
T(x_fcvtzuw1, "fcvtzu w10, h1, #1")
T(x_scvtfw17, "scvtf h0, w9, #17")
T(x_ucvtfw17, "ucvtf h0, w9, #17")
T(x_fcvtzsw17, "fcvtzs w10, h1, #17")
T(x_fcvtzuw17, "fcvtzu w10, h1, #17")
T(x_scvtfw32, "scvtf h0, w9, #32")
T(x_ucvtfw32, "ucvtf h0, w9, #32")
T(x_fcvtzsw32, "fcvtzs w10, h1, #32")
T(x_fcvtzuw32, "fcvtzu w10, h1, #32")
T(x_scvtfx5, "scvtf h0, x9, #5")
T(x_ucvtfx5, "ucvtf h0, x9, #5")
T(x_fcvtzsx5, "fcvtzs x10, h1, #5")
T(x_fcvtzux5, "fcvtzu x10, h1, #5")
T(x_scvtfx40, "scvtf h0, x9, #40")
T(x_ucvtfx40, "ucvtf h0, x9, #40")
T(x_fcvtzsx40, "fcvtzs x10, h1, #40")
T(x_fcvtzux40, "fcvtzu x10, h1, #40")
T(x_scvtfx64, "scvtf h0, x9, #64")
T(x_ucvtfx64, "ucvtf h0, x9, #64")
T(x_fcvtzsx64, "fcvtzs x10, h1, #64")
T(x_fcvtzux64, "fcvtzu x10, h1, #64")
T(x_vscvtf1, "scvtf v0.8h, v1.8h, #1")
T(x_vucvtf1, "ucvtf v0.4h, v1.4h, #1")
T(x_vfcvtzs1, "fcvtzs v0.8h, v1.8h, #1")
T(x_vfcvtzu1, "fcvtzu v0.8h, v1.8h, #1")
T(x_sscvtf1, "scvtf h0, h1, #1")
T(x_sucvtf1, "ucvtf h0, h1, #1")
T(x_sfcvtzs1, "fcvtzs h0, h1, #1")
T(x_sfcvtzu1, "fcvtzu h0, h1, #1")
T(x_vscvtf7, "scvtf v0.8h, v1.8h, #7")
T(x_vucvtf7, "ucvtf v0.4h, v1.4h, #7")
T(x_vfcvtzs7, "fcvtzs v0.8h, v1.8h, #7")
T(x_vfcvtzu7, "fcvtzu v0.8h, v1.8h, #7")
T(x_sscvtf7, "scvtf h0, h1, #7")
T(x_sucvtf7, "ucvtf h0, h1, #7")
T(x_sfcvtzs7, "fcvtzs h0, h1, #7")
T(x_sfcvtzu7, "fcvtzu h0, h1, #7")
T(x_vscvtf16, "scvtf v0.8h, v1.8h, #16")
T(x_vucvtf16, "ucvtf v0.4h, v1.4h, #16")
T(x_vfcvtzs16, "fcvtzs v0.8h, v1.8h, #16")
T(x_vfcvtzu16, "fcvtzu v0.8h, v1.8h, #16")
T(x_sscvtf16, "scvtf h0, h1, #16")
T(x_sucvtf16, "ucvtf h0, h1, #16")
T(x_sfcvtzs16, "fcvtzs h0, h1, #16")
T(x_sfcvtzu16, "fcvtzu h0, h1, #16")
T(x_fmovv, "fmov v0.8h, #-0.140625")
T(x_fmovv4, "fmov v0.4h, #31.0")
T(x_efcmla0, "fcmla v0.8h, v1.8h, v2.h[3], #0")
T(x_efcmla90, "fcmla v0.8h, v1.8h, v2.h[1], #90")
T(x_efcmla180, "fcmla v0.4h, v1.4h, v2.h[1], #180")
T(x_efcmla270, "fcmla v0.8h, v1.8h, v2.h[2], #270")
T(x_efcmlas90, "fcmla v0.4s, v1.4s, v2.s[1], #90")
T(x_efcmlas180, "fcmla v0.4s, v1.4s, v2.s[0], #180")
T(x_sqrdmlah8, "sqrdmlah v0.8h, v1.8h, v2.8h")
T(x_sqrdmlah4, "sqrdmlah v0.4h, v1.4h, v2.4h")
T(x_sqrdmlahs4, "sqrdmlah v0.4s, v1.4s, v2.4s")
T(x_sqrdmlahh, "sqrdmlah h0, h1, h2")
T(x_sqrdmlahs, "sqrdmlah s0, s1, s2")
T(x_sqrdmlahe8, "sqrdmlah v0.8h, v1.8h, v2.h[5]")
T(x_sqrdmlahes, "sqrdmlah v0.4s, v1.4s, v2.s[3]")
T(x_sqrdmlaheh1, "sqrdmlah h0, h1, v2.h[6]")
T(x_sqrdmlahes1, "sqrdmlah s0, s1, v2.s[1]")
T(x_sqrdmlsh8, "sqrdmlsh v0.8h, v1.8h, v2.8h")
T(x_sqrdmlsh4, "sqrdmlsh v0.4h, v1.4h, v2.4h")
T(x_sqrdmlshs4, "sqrdmlsh v0.4s, v1.4s, v2.4s")
T(x_sqrdmlshh, "sqrdmlsh h0, h1, h2")
T(x_sqrdmlshs, "sqrdmlsh s0, s1, s2")
T(x_sqrdmlshe8, "sqrdmlsh v0.8h, v1.8h, v2.h[5]")
T(x_sqrdmlshes, "sqrdmlsh v0.4s, v1.4s, v2.s[3]")
T(x_sqrdmlsheh1, "sqrdmlsh h0, h1, v2.h[6]")
T(x_sqrdmlshes1, "sqrdmlsh s0, s1, v2.s[1]")
T(x_f32zs, "frint32z s0, s1")
T(x_f32zd, "frint32z d0, d1")
T(x_f32zv4, "frint32z v0.4s, v1.4s")
T(x_f32zv2, "frint32z v0.2s, v1.2s")
T(x_f32zvd, "frint32z v0.2d, v1.2d")
T(x_f32xs, "frint32x s0, s1")
T(x_f32xd, "frint32x d0, d1")
T(x_f32xv4, "frint32x v0.4s, v1.4s")
T(x_f32xv2, "frint32x v0.2s, v1.2s")
T(x_f32xvd, "frint32x v0.2d, v1.2d")
T(x_f64zs, "frint64z s0, s1")
T(x_f64zd, "frint64z d0, d1")
T(x_f64zv4, "frint64z v0.4s, v1.4s")
T(x_f64zv2, "frint64z v0.2s, v1.2s")
T(x_f64zvd, "frint64z v0.2d, v1.2d")
T(x_f64xs, "frint64x s0, s1")
T(x_f64xd, "frint64x d0, d1")
T(x_f64xv4, "frint64x v0.4s, v1.4s")
T(x_f64xv2, "frint64x v0.2s, v1.2s")
T(x_f64xvd, "frint64x v0.2d, v1.2d")
T(x_cfinv, "msr nzcv, x9\n cfinv\n mrs x10, nzcv")
T(x_axflag, "msr nzcv, x9\n axflag\n mrs x10, nzcv")
T(x_xaflag, "msr nzcv, x9\n xaflag\n mrs x10, nzcv")
T(x_rmif, "msr nzcv, x9\n rmif x9, #13, #11\n mrs x10, nzcv")
T(x_rmif0, "msr nzcv, x9\n rmif x9, #0, #6\n mrs x10, nzcv")
T(x_rmif62, "msr nzcv, x9\n rmif x9, #62, #15\n mrs x10, nzcv")
T(x_setf8, "msr nzcv, x9\n setf8 w9\n mrs x10, nzcv")
T(x_setf16, "msr nzcv, x9\n setf16 w9\n mrs x10, nzcv")
T(x_setf8z, "msr nzcv, x9\n lsl w9, w9, #8\n setf8 w9\n mrs x10, nzcv")
T(x_setf16z, "msr nzcv, x9\n lsl w9, w9, #16\n setf16 w9\n mrs x10, nzcv")

static const struct { const char *name; tfn fn; } tests[] = {
#define E(n) { #n, n },
	E(t_aese) E(t_aesd) E(t_aesmc) E(t_aesimc)
	E(t_vfadd) E(t_vfadd4) E(t_vfsub) E(t_vfmul) E(t_vfdiv) E(t_vfmla) E(t_vfmls) E(t_vfmax) E(t_vfmin)
	E(t_vfmaxnm) E(t_vfminnm) E(t_vfabd) E(t_vfmulx) E(t_vfaddp) E(t_vfmaxp) E(t_vfminp) E(t_vfmaxnmp)
	E(t_vfminnmp) E(t_vfcmeq) E(t_vfcmge) E(t_vfcmgt) E(t_vfacge) E(t_vfacgt) E(t_vfrecps) E(t_vfrsqrts)
	E(t_efmla) E(t_efmls) E(t_efmul) E(t_efmulx)
	E(t_mfabs) E(t_mfneg) E(t_mfsqrt) E(t_mfrintn) E(t_mfrintm) E(t_mfrintp) E(t_mfrintz) E(t_mfrinta)
	E(t_mfrintx) E(t_mfrinti) E(t_mscvtf) E(t_mucvtf) E(t_mfcvtzs) E(t_mfcvtzu)
	E(t_mfcmgt0) E(t_mfcmeq0) E(t_mfcmlt0) E(t_mfcmge0) E(t_mfcmle0)
	E(t_sfabd) E(t_sfmulx) E(t_sfcmeq) E(t_sfcmge) E(t_sfcmgt) E(t_sfacge) E(t_sfacgt) E(t_sfrecps) E(t_sfrsqrts)
	E(t_fadd) E(t_fsub) E(t_fmul) E(t_fdiv) E(t_fmax) E(t_fmin) E(t_fmaxnm) E(t_fminnm) E(t_fnmul)
	E(t_fmadd) E(t_fmsub) E(t_fnmadd) E(t_fnmsub) E(t_fabs) E(t_fneg) E(t_fsqrt)
	E(t_frintn) E(t_frintp) E(t_frintm) E(t_frintz) E(t_frinta) E(t_frintx) E(t_frinti) E(t_fmovi)
	E(t_fcmp) E(t_fcmpe) E(t_fcmp0) E(t_fcmpe0) E(t_fcsel) E(t_fccmp) E(t_fccmpe)
	E(t_scvtfw) E(t_scvtfx) E(t_ucvtfw) E(t_ucvtfx) E(t_fcvtzsw) E(t_fcvtzsx) E(t_fcvtzuw) E(t_fcvtzux)
	E(t_fmovwh) E(t_fmovhw)
	E(t_fcmla0) E(t_fcmla90) E(t_fcmla180) E(t_fcmla270) E(t_fcmlas0) E(t_fcmlas90) E(t_fcmlas180) E(t_fcmlad270)
	E(t_fcadd90) E(t_fcadd270) E(t_fcadds90)
	E(t_sha1c) E(t_sha1p) E(t_sha1m) E(t_sha1h) E(t_sha1su0) E(t_sha1su1) E(t_sha256h) E(t_sha256h2) E(t_sha256su0) E(t_sha256su1) E(t_pmull) E(t_pmull2)
	E(x_sefmla) E(x_sefmls) E(x_sefmul) E(x_sefmulx) E(x_pfaddp) E(x_pfmaxnmp) E(x_pfmaxp)
	E(x_pfminnmp) E(x_pfminp) E(x_fmaxnmv) E(x_fmaxv) E(x_fminnmv) E(x_fminv) E(x_vfcvtns)
	E(x_sfcvtns) E(x_rfcvtnsw) E(x_rfcvtnsx) E(x_vfcvtnu) E(x_sfcvtnu) E(x_rfcvtnuw) E(x_rfcvtnux)
	E(x_vfcvtms) E(x_sfcvtms) E(x_rfcvtmsw) E(x_rfcvtmsx) E(x_vfcvtmu) E(x_sfcvtmu) E(x_rfcvtmuw)
	E(x_rfcvtmux) E(x_vfcvtas) E(x_sfcvtas) E(x_rfcvtasw) E(x_rfcvtasx) E(x_vfcvtau) E(x_sfcvtau)
	E(x_rfcvtauw) E(x_rfcvtaux) E(x_vfcvtps) E(x_sfcvtps) E(x_rfcvtpsw) E(x_rfcvtpsx) E(x_vfcvtpu)
	E(x_sfcvtpu) E(x_rfcvtpuw) E(x_rfcvtpux) E(x_vfrecpe) E(x_sfrecpe) E(x_vfrsqrte) E(x_sfrsqrte)
	E(x_sfrecpx) E(x_sscvtf) E(x_sucvtf) E(x_sfcvtzs) E(x_sfcvtzu) E(x_sfcmeq0) E(x_sfcmge0)
	E(x_sfcmgt0) E(x_sfcmle0) E(x_sfcmlt0) E(x_scvtfw1) E(x_ucvtfw1) E(x_fcvtzsw1) E(x_fcvtzuw1)
	E(x_scvtfw17) E(x_ucvtfw17) E(x_fcvtzsw17) E(x_fcvtzuw17) E(x_scvtfw32) E(x_ucvtfw32) E(x_fcvtzsw32)
	E(x_fcvtzuw32) E(x_scvtfx5) E(x_ucvtfx5) E(x_fcvtzsx5) E(x_fcvtzux5) E(x_scvtfx40) E(x_ucvtfx40)
	E(x_fcvtzsx40) E(x_fcvtzux40) E(x_scvtfx64) E(x_ucvtfx64) E(x_fcvtzsx64) E(x_fcvtzux64) E(x_vscvtf1)
	E(x_vucvtf1) E(x_vfcvtzs1) E(x_vfcvtzu1) E(x_sscvtf1) E(x_sucvtf1) E(x_sfcvtzs1) E(x_sfcvtzu1)
	E(x_vscvtf7) E(x_vucvtf7) E(x_vfcvtzs7) E(x_vfcvtzu7) E(x_sscvtf7) E(x_sucvtf7) E(x_sfcvtzs7)
	E(x_sfcvtzu7) E(x_vscvtf16) E(x_vucvtf16) E(x_vfcvtzs16) E(x_vfcvtzu16) E(x_sscvtf16) E(x_sucvtf16)
	E(x_sfcvtzs16) E(x_sfcvtzu16) E(x_fmovv) E(x_fmovv4) E(x_efcmla0) E(x_efcmla90) E(x_efcmla180)
	E(x_efcmla270) E(x_efcmlas90) E(x_efcmlas180) E(x_sqrdmlah8) E(x_sqrdmlah4) E(x_sqrdmlahs4) E(x_sqrdmlahh)
	E(x_sqrdmlahs) E(x_sqrdmlahe8) E(x_sqrdmlahes) E(x_sqrdmlaheh1) E(x_sqrdmlahes1) E(x_sqrdmlsh8) E(x_sqrdmlsh4)
	E(x_sqrdmlshs4) E(x_sqrdmlshh) E(x_sqrdmlshs) E(x_sqrdmlshe8) E(x_sqrdmlshes) E(x_sqrdmlsheh1) E(x_sqrdmlshes1)
	E(x_f32zs) E(x_f32zd) E(x_f32zv4) E(x_f32zv2) E(x_f32zvd) E(x_f32xs) E(x_f32xd)
	E(x_f32xv4) E(x_f32xv2) E(x_f32xvd) E(x_f64zs) E(x_f64zd) E(x_f64zv4) E(x_f64zv2)
	E(x_f64zvd) E(x_f64xs) E(x_f64xd) E(x_f64xv4) E(x_f64xv2) E(x_f64xvd) E(x_cfinv)
	E(x_axflag) E(x_xaflag) E(x_rmif) E(x_rmif0) E(x_rmif62) E(x_setf8) E(x_setf16)
	E(x_setf8z) E(x_setf16z)
};

int run(void)
{
	uint64_t all = 1469598103934665603ULL;
	for (unsigned t = 0; t < sizeof tests / sizeof tests[0]; t++) {
		uint64_t h = 1469598103934665603ULL;
		rng = 0x9e3779b97f4a7c15ULL ^ (t * 0x100000001b3ULL);
#ifdef PROGRESS
		say("> "); say(tests[t].name); say("\n");     /* hardware diagnosis: which test faults */
#endif
		for (int i = 0; i < 1500; i++) {
			fill(D); fill(A); fill(B);
			X[0] = next(); X[1] = 0;
#ifdef DUMP
			uint8_t in_a[16], in_b[16], in_d[16];
			for (int k = 0; k < 16; k++) { in_a[k] = A[k]; in_b[k] = B[k]; in_d[k] = D[k]; }
#endif
			uint64_t fpcr = (uint64_t)(i & 3) << 22 | ((i / 4) % 3 == 0 ? 1ULL << 25 : 0);
			__asm__ volatile("msr fpcr, %0\n msr fpsr, xzr" :: "r"(fpcr));
			tests[t].fn();
			uint64_t fpsr;
			__asm__ volatile("mrs %0, fpsr\n msr fpcr, xzr" : "=r"(fpsr));
			uint8_t buf[16 + 8 + 1];
			for (int k = 0; k < 16; k++) buf[k] = D[k];
			for (int k = 0; k < 8; k++) buf[16 + k] = (uint8_t)(X[1] >> (8 * k));
			buf[24] = (uint8_t)((fpsr & 0x9f) | (fpsr >> 27 & 1) << 5);      /* with QC */
			for (unsigned k = 0; k < sizeof buf; k++) { h ^= buf[k]; h *= 1099511628211ULL; }
#ifdef DUMP
			{       /* -DDUMP=t_name: every iteration of that test (inputs, fpcr, result, x10, fpsr) */
				static const char want[] = U1B_STR(DUMP);
				const char *nm = tests[t].name; unsigned k = 0;
				while (want[k] && nm[k] == want[k]) k++;
				if (!want[k] && !nm[k]) {
					uint64_t a0 = 0, b0 = 0, d0 = 0, r0 = 0;
					for (int j = 7; j >= 0; j--) { a0 = a0 << 8 | in_a[j]; b0 = b0 << 8 | in_b[j]; d0 = d0 << 8 | in_d[j]; r0 = r0 << 8 | D[j]; }
					hex((uint64_t)i); say(" fpcr "); hex(fpcr); say(" a "); hex(a0); say(" b "); hex(b0);
					say(" d "); hex(d0); say(" -> "); hex(r0); say(" x10 "); hex(X[1]); say(" fpsr "); hex(fpsr & 0x9f); say("\n");
				}
			}
#endif
		}
		say(tests[t].name); say(" "); hex(h); say("\n");
		all ^= h; all *= 1099511628211ULL;
	}
	say("u1btest: all "); hex(all); say("\n");
	return 0;
}

// The kernel starts a static program with SP only 8-byte aligned (argc + envc + applec + 4 slots of
// 8 bytes, exec_copyout_strings). The real Cortex-A72 raises an SP alignment fault (SIGBUS) at the
// first stack access; QEMU does not check. So align SP before any C code (DEVLOG 2026-12-22).
#ifdef __linux__
#define START_C "start_c"
#else
#define START_C "_start_c"
#endif
void __attribute__((noreturn, used)) start_c(void)
{
	sys3(1, run(), 0, 0);
	for (;;) { }
}

void __attribute__((naked, noreturn)) _start(void)
{
	__asm__ volatile("mov x9, sp\n and sp, x9, #0xfffffffffffffff0\n mov x29, xzr\n mov x30, xzr\n b " START_C);
}
