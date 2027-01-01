/*
 * SPDX-License-Identifier: BSD-2-Clause
 * The kernel's crypto loops (xnu/a72/a72_run.c, a72_ext.c) against a processor that has the instructions.
 *
 * Makes random programs of the instructions that a72_run() knows, with a loop around, runs each one directly and with the
 * kernel's code, and compares all registers, the flags and the memory. tests/a72run/run.sh [PROGRAMS] [SEED]
 */
#include <shim.h>
#include <stdlib.h>
#include <sys/mman.h>

bool a72_ext_emulate(arm_saved_state_t *ss, uint32_t w);
extern uint64_t a72_run_counts[2];
struct thread the_thread;
uint64_t a72_dop(uint32_t a, uint64_t b, uint64_t c, uint64_t d, uint32_t e, uint32_t *f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; abort(); }
int proc_selfpid(void) { return 1; }

#define MEMORY (1u << 20)
static uint8_t *memory, *before, *direct;
static uint32_t *code;
static uint64_t allowed_end;    /* what copyin may read of the code */

int copyin(user_addr_t from, void *to, size_t n)
{
	if ((from >= (uint64_t)code && from + n <= allowed_end) || (from >= (uint64_t)memory && from + n <= (uint64_t)memory + MEMORY)) {
		memcpy(to, (void *)from, n);
		return 0;
	}
	return 14;
}
int copyout(const void *from, user_addr_t to, size_t n)
{
	if (to < (uint64_t)memory || to + n > (uint64_t)memory + MEMORY) { return 14; }
	memcpy((void *)to, from, n);
	return 0;
}

struct state { uint64_t x[28]; uint8_t v[32][16]; uint64_t nzcv, code, leave; };        /* offsets: below */
void run_direct(struct state *);
__asm__(".text\n.globl run_direct\nrun_direct:\n"
    "sub sp, sp, #192\nstp x19, x20, [sp]\nstp x21, x22, [sp, #16]\nstp x23, x24, [sp, #32]\nstp x25, x26, [sp, #48]\n"
    "stp x27, x28, [sp, #64]\nstp x29, x30, [sp, #80]\nstp d8, d9, [sp, #96]\nstp d10, d11, [sp, #112]\nstp d12, d13, [sp, #128]\n"
    "stp d14, d15, [sp, #144]\nmov x28, x0\nadr x1, 1f\nstr x1, [x28, #752]\nldr x1, [x28, #736]\nmsr nzcv, x1\nadd x1, x28, #224\n"
    "ld1 {v0.16b-v3.16b}, [x1], #64\nld1 {v4.16b-v7.16b}, [x1], #64\nld1 {v8.16b-v11.16b}, [x1], #64\nld1 {v12.16b-v15.16b}, [x1], #64\n"
    "ld1 {v16.16b-v19.16b}, [x1], #64\nld1 {v20.16b-v23.16b}, [x1], #64\nld1 {v24.16b-v27.16b}, [x1], #64\nld1 {v28.16b-v31.16b}, [x1]\n"
    "ldp x0, x1, [x28]\nldp x2, x3, [x28, #16]\nldp x4, x5, [x28, #32]\nldp x6, x7, [x28, #48]\nldp x8, x9, [x28, #64]\n"
    "ldp x10, x11, [x28, #80]\nldp x12, x13, [x28, #96]\nldp x14, x15, [x28, #112]\nldp x16, x17, [x28, #128]\nldp x18, x19, [x28, #144]\n"
    "ldp x20, x21, [x28, #160]\nldp x22, x23, [x28, #176]\nldp x24, x25, [x28, #192]\nldp x26, x27, [x28, #208]\nldr x30, [x28, #744]\nbr x30\n"
    "1:\nstp x0, x1, [x28]\nstp x2, x3, [x28, #16]\nstp x4, x5, [x28, #32]\nstp x6, x7, [x28, #48]\nstp x8, x9, [x28, #64]\n"
    "stp x10, x11, [x28, #80]\nstp x12, x13, [x28, #96]\nstp x14, x15, [x28, #112]\nstp x16, x17, [x28, #128]\nstp x18, x19, [x28, #144]\n"
    "stp x20, x21, [x28, #160]\nstp x22, x23, [x28, #176]\nstp x24, x25, [x28, #192]\nstp x26, x27, [x28, #208]\nmrs x1, nzcv\nstr x1, [x28, #736]\n"
    "add x1, x28, #224\nst1 {v0.16b-v3.16b}, [x1], #64\nst1 {v4.16b-v7.16b}, [x1], #64\nst1 {v8.16b-v11.16b}, [x1], #64\n"
    "st1 {v12.16b-v15.16b}, [x1], #64\nst1 {v16.16b-v19.16b}, [x1], #64\nst1 {v20.16b-v23.16b}, [x1], #64\nst1 {v24.16b-v27.16b}, [x1], #64\n"
    "st1 {v28.16b-v31.16b}, [x1]\nldp x19, x20, [sp]\nldp x21, x22, [sp, #16]\nldp x23, x24, [sp, #32]\nldp x25, x26, [sp, #48]\n"
    "ldp x27, x28, [sp, #64]\nldp x29, x30, [sp, #80]\nldp d8, d9, [sp, #96]\nldp d10, d11, [sp, #112]\nldp d12, d13, [sp, #128]\n"
    "ldp d14, d15, [sp, #144]\nadd sp, sp, #192\nret\n");

static uint64_t seed;
static uint32_t
rnd(void)
{
	seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
	return (uint32_t)(seed >> 20);
}

enum kind { V, M, MX, L, LR, AI, AR, LG, ADR, SKIP, HINT };
/* fixed bits, bits to choose freely, what the registers are for */
static const struct { const char *name; uint32_t value, free; enum kind kind; unsigned count; } set[] = {
	{ "aese", 0x4E284800, 0, V }, { "aesd", 0x4E285800, 0, V }, { "aesmc", 0x4E286800, 0, V }, { "aesimc", 0x4E287800, 0, V },
	{ "sha1h", 0x5E280800, 0, V }, { "sha1su1", 0x5E281800, 0, V }, { "sha256su0", 0x5E282800, 0, V },
	{ "sha1c", 0x5E000000, 0x1F0000, V }, { "sha1p", 0x5E001000, 0x1F0000, V }, { "sha1m", 0x5E002000, 0x1F0000, V },
	{ "sha1su0", 0x5E003000, 0x1F0000, V }, { "sha256h", 0x5E004000, 0x1F0000, V }, { "sha256h2", 0x5E005000, 0x1F0000, V },
	{ "sha256su1", 0x5E006000, 0x1F0000, V }, { "pmull", 0x0EE0E000, 0x1F0000, V }, { "pmull2", 0x4EE0E000, 0x1F0000, V },
#define CRYPTO 16
	{ "and", 0x4E201C00, 0x1F0000, V }, { "bic", 0x4E601C00, 0x1F0000, V }, { "orr", 0x4EA01C00, 0x1F0000, V },
	{ "eor", 0x6E201C00, 0x1F0000, V }, { "add.2d", 0x4EE08400, 0x1F0000, V }, { "add.4s", 0x4EA08400, 0x1F0000, V },
	{ "tbl", 0x4E000000, 0x1F0000, V }, { "ext", 0x6E000000, 0x1F7800, V }, { "rev32", 0x6E200800, 0, V }, { "rev64", 0x4E200800, 0, V },
	{ "shl", 0x4F405400, 0x3F0000, V }, { "ushr", 0x6F400400, 0x3F0000, V }, { "sshr", 0x4F400400, 0x3F0000, V },
	{ "ldr q", 0x3DC00000, 0x01FC00, M }, { "str q", 0x3D800000, 0x01FC00, M },
	{ "ldur q", 0x3CC00000, 0x1FF000, M }, { "stur q", 0x3C800000, 0x1FF000, M },
	{ "ldr q post", 0x3CC00400, 0x1FF000, M }, { "str q post", 0x3C800400, 0x1FF000, M },
	{ "ldr q pre", 0x3CC00C00, 0x1FF000, M }, { "str q pre", 0x3C800C00, 0x1FF000, M },
	{ "ldr q lsl", 0x3CE06800, 0x1000, MX }, { "ldr q uxtw", 0x3CE04800, 0x1000, MX }, { "ldr q sxtw", 0x3CE0C800, 0x1000, MX },
	{ "ldr q sxtx", 0x3CE0E800, 0x1000, MX }, { "str q lsl", 0x3CA06800, 0x1000, MX }, { "str q sxtw", 0x3CA0C800, 0x1000, MX },
	{ "ldp q", 0xAD400000, 0x3F8000, LR }, { "stp q", 0xAD000000, 0x3F8000, LR }, { "ldp q post", 0xACC00000, 0x3F8000, LR },
	{ "stp q post", 0xAC800000, 0x3F8000, LR }, { "ldp q pre", 0xADC00000, 0x3F8000, LR }, { "stp q pre", 0xAD800000, 0x3F8000, LR },
	{ "ld1 1", 0x4C407000, 0xC00, M }, { "ld1 2", 0x4C40A000, 0xC00, M }, { "ld1 3", 0x4C406000, 0xC00, M }, { "ld1 4", 0x4C402000, 0xC00, M },
	{ "st1 1", 0x4C007000, 0xC00, M }, { "st1 2", 0x4C00A000, 0xC00, M }, { "st1 3", 0x4C006000, 0xC00, M }, { "st1 4", 0x4C002000, 0xC00, M },
	{ "ld1 1 post", 0x4CDF7000, 0xC00, M }, { "ld1 2 post", 0x4CDFA000, 0xC00, M }, { "ld1 3 post", 0x4CDF6000, 0xC00, M },
	{ "ld1 4 post", 0x4CDF2000, 0xC00, M }, { "st1 1 post", 0x4C9F7000, 0xC00, M }, { "st1 4 post", 0x4C9F2000, 0xC00, M },
	{ "ld1 1 post x", 0x4CC07000, 0xC00, MX }, { "st1 2 post x", 0x4C80A000, 0xC00, MX },
	{ "add imm", 0x11000000, 0x807FFC00, AI }, { "sub imm", 0x51000000, 0x807FFC00, AI }, { "adds imm", 0x31000000, 0x807FFC00, AI },
	{ "subs imm", 0x71000000, 0x807FFC00, AI }, { "add reg", 0x0B000000, 0x80007C00, AR }, { "sub reg", 0x4B400000, 0x80007C00, AR },
	{ "adds reg", 0x2B800000, 0x80007C00, AR }, { "subs reg", 0x6B000000, 0x80007C00, AR }, { "and reg", 0x0A000000, 0x80607C00, AR },
	{ "orr reg", 0x2A000000, 0x80607C00, AR }, { "eor reg", 0x4A000000, 0x80607C00, AR }, { "mov reg", 0x2A0003E0, 0x80000000, LG },
	{ "adrp", 0x90000000, 0x60FFFFE0, ADR }, { "b.cond", 0x54000000, 0xF, SKIP }, { "cbz", 0x34000000, 0x81000000, SKIP },
	{ "b", 0x14000000, 0, SKIP }, { "nop", 0xD503201F, 0, HINT }, { "bti", 0xD503241F, 0xC0, HINT },
};
#define SET (sizeof(set) / sizeof(set[0]))
static uint64_t used[SET];

/* One instruction. Data goes to x0-x15, addresses are x20-x23, indices x24 and x25, the loop counts in x27. */
static uint32_t
make(unsigned i, unsigned left)
{
	uint32_t w = set[i].value | (((rnd() & 0xFFFF) << 16 | (rnd() & 0xFFFF)) & set[i].free);
	unsigned data = rnd() % 17;
	used[i]++;
	data = data == 16 ? 31 : data;
	switch (set[i].kind) {
	case V: w |= rnd() & 0x3FF; break;
	case M: w |= (20 + rnd() % 4) << 5 | (rnd() & 31); break;
	case MX: w |= (20 + rnd() % 4) << 5 | (rnd() & 31) | (24 + rnd() % 2) << 16; break;
	case LR: { unsigned a = rnd() & 31, b = (a + 1 + rnd() % 31) & 31; w |= (20 + rnd() % 4) << 5 | a | b << 10; break; }
	case AI: w &= rnd() % 4 ? ~0u : ~0x3FFC00u; w |= (rnd() % 16) << 5 | ((w >> 29) & 1 ? data : rnd() % 16); break;
	case AR: w |= data << 5 | rnd() % 16 | (rnd() % 4 ? rnd() % 16 : 31) << 16; break;
	case LG: w |= rnd() % 16 | data << 16; break;
	case ADR: w |= rnd() % 16; break;
	case SKIP: {                                            /* forwards, inside the loop */
		unsigned by = 1 + rnd() % 3;
		by = by > left ? 1 : by;
		w |= set[i].value == 0x14000000 ? by : by << 5 | (set[i].value == 0x34000000 ? rnd() % 16 : 0);
		break;
	}
	default: break;
	}
	return w;
}

int
main(int argc, char **argv)
{
	unsigned programs = argc > 1 ? (unsigned)atoi(argv[1]) : 2000, bad = 0;
	seed = argc > 2 ? strtoull(argv[2], NULL, 0) : 20270101;
	memory = mmap(NULL, MEMORY, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	before = malloc(MEMORY); direct = malloc(MEMORY);
	code = mmap(NULL, 16384, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	for (unsigned i = 0; i < MEMORY / 4; i++) { ((uint32_t *)before)[i] = rnd(); }

	for (unsigned p = 0; p < programs && bad < 10; p++) {
		static struct state a, b;
		static arm_neon_saved_state_t ns;
		static arm_saved_state_t ss;
		unsigned n = 8 + rnd() % 60, start = rnd() % 2 ? rnd() % 64 : 1024 - rnd() % 40, rounds = 1 + rnd() % 4, at = start;

		code[at++] = make(rnd() % CRYPTO, 0);
		for (unsigned i = 0; i < n; i++) { code[at++] = make(rnd() % SET, n - i); }
		if (rnd() % 2) {
			code[at++] = 0xF100077B;                /* subs x27, x27, #1 */
			code[at] = 0x54000001 | ((start - at) & 0x7FFFF) << 5; at++;       /* b.ne start */
		} else {                                        /* leaves the program's flags for the comparison */
			code[at++] = 0xD100077B;                /* sub x27, x27, #1 */
			code[at] = 0xB500001B | ((start - at) & 0x7FFFF) << 5; at++;       /* cbnz x27, start */
		}
		const unsigned end = at;
		code[at++] = 0xF9417B9E;                        /* ldr x30, [x28, #752]; br x30 */
		code[at++] = 0xD61F03C0;
		__builtin___clear_cache((char *)&code[start], (char *)&code[at]);
		allowed_end = (uint64_t)(code + 4096);

		for (unsigned i = 0; i < 28; i++) { a.x[i] = rnd() % 4 == 0 ? rnd() % 3 : (uint64_t)rnd() << 32 ^ rnd() ^ (uint64_t)rnd() << 50; }
		for (unsigned i = 20; i < 24; i++) { a.x[i] = (uint64_t)memory + MEMORY / 2 + rnd() % 4096; }
		for (unsigned i = 0; i < 512; i++) { a.v[i / 16][i % 16] = (uint8_t)(rnd() % 3 ? rnd() : rnd() % 20); }
		a.x[24] = rnd() % 200; a.x[25] = (uint64_t)-(int64_t)(rnd() % 200) ; a.x[27] = rounds;
		if (rnd() % 2) { a.x[24] = rnd() % 200; a.x[25] = rnd() % 200; }
		for (unsigned i = 0; i < n + 1; i++) {           /* UXTW of a negative number would leave the memory */
			if ((code[start + i] & 0xFFE0EC00) == 0x3CE04800) { a.x[25] = rnd() % 200; }
		}
		a.nzcv = (uint64_t)(rnd() & 15) << 28;
		a.code = (uint64_t)&code[start];
		b = a;

		memcpy(memory, before, MEMORY);
		run_direct(&a);
		memcpy(direct, memory, MEMORY);
		memcpy(memory, before, MEMORY);

		memset(&ss, 0, sizeof(ss));
		memcpy(ss.ss_64.x, b.x, sizeof(b.x));
		memcpy(ns.ns_64.v.q, b.v, sizeof(b.v));
		ss.ss_64.cpsr = (uint32_t)b.nzcv;
		ss.ss_64.pc = b.code;
		the_thread.machine.uNeon = &ns;
		unsigned traps = 0;
		const char *why = NULL;
		while (ss.ss_64.pc != (uint64_t)&code[end] && ++traps < 3) {
			if (!a72_ext_emulate(&ss, *(uint32_t *)ss.ss_64.pc)) { break; }
			ss.ss_64.pc += 4;                       /* as sweet_a64e_emulate() does */
		}
		if (ss.ss_64.pc != (uint64_t)&code[end]) {
			static char text[80];
			snprintf(text, sizeof(text), "stopped at instruction %d of %u: %08x", (int)((uint32_t *)ss.ss_64.pc - &code[start]), end - start, *(uint32_t *)ss.ss_64.pc);
			why = text;
		} else if (traps != 1) {
			why = "more than one trap";
		} else if (memcmp(ss.ss_64.x, a.x, sizeof(a.x)) != 0) {
			why = "general registers";
		} else if (memcmp(ns.ns_64.v.q, a.v, sizeof(a.v)) != 0) {
			why = "vector registers";
		} else if (ss.ss_64.cpsr != (uint32_t)a.nzcv) {
			why = "flags";
		} else if (memcmp(memory, direct, MEMORY) != 0) {
			why = "memory";
		}
		if (why) {
			bad++;
			printf("FAIL: program %u (%u instructions, %u rounds): %s\n", p, end - start, rounds, why);
			if (bad == 1) {
				for (unsigned i = 0; i < 28; i++) { if (ss.ss_64.x[i] != a.x[i]) { printf("  x%u %016llx, not %016llx\n", i, (unsigned long long)ss.ss_64.x[i], (unsigned long long)a.x[i]); } }
				for (unsigned i = 0; i < 32; i++) { if (memcmp(&ns.ns_64.v.q[i], a.v[i], 16)) { printf("  v%u\n", i); } }
				for (unsigned i = start; i < end; i++) { printf("%08x ", code[i]); }
				printf("\n");
			}
		}
	}
	unsigned never = 0;
	for (unsigned i = 0; i < SET; i++) { if (!used[i]) { never++; printf("never made: %s\n", set[i].name); } }
	printf("%s: %u programs, %u bad, %zu kinds of instructions, %llu done after the first of a run\n", bad || never ? "FAIL" : "PASS",
	    programs, bad, SET, (unsigned long long)a72_run_counts[1]);
	return bad || never;
}
