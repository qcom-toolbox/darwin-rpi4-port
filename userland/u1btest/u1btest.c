// SPDX-License-Identifier: BSD-2-Clause
// M12 U1b: reference test for the kernel's emulation of AES, SHA, PMULL, FP16 arithmetic, FCMLA and FCADD.
// Run it on a CPU that has these instructions (QEMU virt -cpu max: the reference) and on the
// Cortex-A72 model (raspi4b: the kernel emulates them); every line must be identical.
// Each test: 1500 iterations of random/special inputs in v0 (accumulator), v1, v2 and x9, all four
// rounding modes, FPCR.DN on every third group; the hash covers the result register, x10 (integer
// results, NZCV), and the FPSR flags. Static, raw syscalls, no libSystem.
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
			buf[24] = (uint8_t)(fpsr & 0x9f);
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
