/*
 * SPDX-License-Identifier: BSD-2-Clause
 * darwin-rpi4: one trap for a whole loop of AES, SHA or PMULL instructions instead of one for each of them.
 *
 * The BCM2711 has no crypto instructions. Each one traps, about a microsecond; SHA-256 has 56 of them for 64 bytes, and
 * XNU checks the signature of everything it starts (12.6: 263 million such traps in the first 23 minutes). What stands
 * between them in libcorecrypto's loops is little: moving and adding vectors, loads and stores, counting, a branch back.
 * So after the first one the kernel goes on by itself, as long as it knows the instructions, and returns to the program
 * at the first one that it does not know, that the program may not do (so that it faults there as always), or after
 * A72_RUN_MAX instructions, because nobody else gets this CPU's kernel stack meanwhile.
 *
 * Only instructions that the CPU has are done here besides the crypto ones, so leaving off at any place is right.
 * tests/a72run compares every one of them with a processor that has them all.
 *
 * Boot argument a72_run=0 turns it off.
 */
#include <pexpert/arm64/board_config.h>

#if defined(ARM64_BOARD_CONFIG_BCM2711)
#include <mach/mach_types.h>
#include <mach/arm/thread_status.h>
#include <kern/misc_protos.h>
#include <kern/startup.h>

void a72_run(arm_saved_state_t *ss, arm_neon_saved_state64_t *ns);
extern bool a72_crypto_one(arm_neon_saved_state64_t *ns, uint32_t w);
uint64_t a72_run_counts[2];             /* traps that went on, instructions done that way */

#define A72_RUN_MAX 4096
#define CODE_WORDS  128

static TUNABLE(bool, a72_run_on, "a72_run", true);

union vec { uint8_t b[16]; uint32_t s[4]; uint64_t d[2]; };

static uint64_t
xr(arm_saved_state64_t *st, unsigned r, bool sp)
{
	return r < 29 ? st->x[r] : r == 29 ? st->fp : r == 30 ? st->lr : sp ? st->sp : 0;
}

static void
xw(arm_saved_state64_t *st, unsigned r, bool sp, uint64_t v)
{
	if (r < 29) {
		st->x[r] = v;
	} else if (r == 29) {
		st->fp = v;
	} else if (r == 30) {
		st->lr = v;
	} else if (sp) {
		st->sp = v;
	}
}

static bool
condition(uint32_t cpsr, unsigned cond)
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
	default: return true;
	}
	return (cond & 1) ? !r : r;
}

/* a + b + carry with the flags */
static uint64_t
add_flags(arm_saved_state64_t *st, uint64_t a, uint64_t b, unsigned carry, bool wide)
{
	uint64_t r = a + b + carry;
	unsigned n, z, c, v;
	if (wide) {
		c = carry ? r <= a : r < a;
		n = r >> 63; z = r == 0; v = (~(a ^ b) & (a ^ r)) >> 63;
	} else {
		uint32_t x = (uint32_t)a, y = (uint32_t)b, s = (uint32_t)((uint64_t)x + y + carry);
		c = ((uint64_t)x + y + carry) >> 32 & 1;
		n = s >> 31; z = s == 0; v = (~(x ^ y) & (x ^ s)) >> 31;
		r = s;
	}
	st->cpsr = (st->cpsr & 0x0fffffff) | (n << 31 | z << 30 | c << 29 | v << 28);
	return r;
}

/* Vector instructions without memory. Only the 128-bit forms. */
static bool
vector_op(arm_neon_saved_state64_t *ns, uint32_t w)
{
	union vec n, m, d;
	const unsigned rd = w & 31, rn = (w >> 5) & 31, rm = (w >> 16) & 31;

	memcpy(&n, &ns->v.q[rn], 16);
	memcpy(&m, &ns->v.q[rm], 16);
	memcpy(&d, &ns->v.q[rd], 16);

	switch (w & 0xFFE0FC00) {
	case 0x4E201C00: d.d[0] = n.d[0] & m.d[0]; d.d[1] = n.d[1] & m.d[1]; goto done;                 /* AND */
	case 0x4E601C00: d.d[0] = n.d[0] & ~m.d[0]; d.d[1] = n.d[1] & ~m.d[1]; goto done;               /* BIC */
	case 0x4EA01C00: d.d[0] = n.d[0] | m.d[0]; d.d[1] = n.d[1] | m.d[1]; goto done;                 /* ORR, MOV */
	case 0x6E201C00: d.d[0] = n.d[0] ^ m.d[0]; d.d[1] = n.d[1] ^ m.d[1]; goto done;                 /* EOR */
	case 0x4EE08400: d.d[0] = n.d[0] + m.d[0]; d.d[1] = n.d[1] + m.d[1]; goto done;                 /* ADD .2D */
	case 0x4EA08400:                                                                                /* ADD .4S */
		for (unsigned i = 0; i < 4; i++) {
			d.s[i] = n.s[i] + m.s[i];
		}
		goto done;
	case 0x4E000000: {                                                                              /* TBL, one register */
		union vec r;
		for (unsigned i = 0; i < 16; i++) {
			r.b[i] = m.b[i] < 16 ? n.b[m.b[i]] : 0;
		}
		d = r;
		goto done;
	}
	default:
		break;
	}
	if ((w & 0xFFE08400) == 0x6E000000) {                   /* EXT .16B */
		unsigned by = ((w >> 11) & 15) * 8;
		uint64_t a = n.d[0], b = n.d[1], c = m.d[0], e = m.d[1];
		if (by >= 64) {
			a = b; b = c; c = e;
			by -= 64;
		}
		d.d[0] = by ? a >> by | b << (64 - by) : a;
		d.d[1] = by ? b >> by | c << (64 - by) : b;
		goto done;
	}
	if ((w & 0xFFFFFC00) == 0x6E200800) {                   /* REV32 .16B */
		for (unsigned i = 0; i < 4; i++) {
			d.s[i] = __builtin_bswap32(n.s[i]);
		}
		goto done;
	}
	if ((w & 0xFFFFFC00) == 0x4E200800) {                   /* REV64 .16B */
		d.d[0] = __builtin_bswap64(n.d[0]);
		d.d[1] = __builtin_bswap64(n.d[1]);
		goto done;
	}
	const unsigned by = (w >> 16) & 63;
	switch (w & 0xFFC0FC00) {                               /* shifts, .2D */
	case 0x4F405400: d.d[0] = n.d[0] << by; d.d[1] = n.d[1] << by; goto done;                       /* SHL */
	case 0x6F400400:                                                                                /* USHR by 64 - by */
		d.d[0] = by ? n.d[0] >> (64 - by) : 0; d.d[1] = by ? n.d[1] >> (64 - by) : 0;
		goto done;
	case 0x4F400400:                                                                                /* SSHR */
		d.d[0] = (uint64_t)((int64_t)n.d[0] >> (by ? 64 - by : 63));
		d.d[1] = (uint64_t)((int64_t)n.d[1] >> (by ? 64 - by : 63));
		goto done;
	default:
		return false;
	}
done:
	memcpy(&ns->v.q[rd], &d, 16);
	return true;
}

/* Loads and stores of whole vector registers. false: not one of these, or the program may not. Nothing has changed then. */
static bool
vector_memory(arm_saved_state64_t *st, arm_neon_saved_state64_t *ns, uint32_t w)
{
	const unsigned rt = w & 31, rn = (w >> 5) & 31;
	uint64_t at = xr(st, rn, true), back = 0;
	unsigned count = 1, rt2 = 0;
	bool load = (w >> 22) & 1, write_back = false, pair = false;
	uint8_t bytes[64];

	if ((w & 0xFF800000) == 0x3D800000) {                   /* LDR, STR Qt, [Xn, #imm] */
		at += ((w >> 10) & 0xFFF) * 16;
	} else if ((w & 0xFFA00000) == 0x3C800000) {            /* LDUR, STUR, and with the address counted on */
		int64_t by = (int32_t)(w << 11) >> 23;
		unsigned kind = (w >> 10) & 3;
		if (kind == 2) {
			return false;
		}
		back = at + (uint64_t)by;
		write_back = kind != 0;
		at = kind == 1 ? at : back;
	} else if ((w & 0xFFA00C00) == 0x3CA00800) {            /* LDR, STR Qt, [Xn, Xm] */
		uint64_t x = xr(st, (w >> 16) & 31, false);
		switch ((w >> 13) & 7) {
		case 2: x = (uint32_t)x; break;
		case 3: case 7: break;
		case 6: x = (uint64_t)(int64_t)(int32_t)x; break;
		default: return false;
		}
		at += (w >> 12) & 1 ? x << 4 : x;
	} else if ((w & 0xFE000000) == 0xAC000000) {            /* LDP, STP Qt, Qt2 */
		int64_t by = ((int32_t)(w << 10) >> 25) * 16;
		unsigned kind = (w >> 23) & 3;
		if (kind == 0) {
			return false;                           /* LDNP */
		}
		back = at + (uint64_t)by;
		write_back = kind != 2;
		at = kind == 1 ? at : back;
		pair = true;
		rt2 = (w >> 10) & 31;
		count = 2;
		if (load && rt == rt2) {
			return false;
		}
	} else if ((w & 0xFFBF0000) == 0x4C000000 || (w & 0xFFA00000) == 0x4C800000) {   /* LD1, ST1 of 1 to 4 registers */
		switch ((w >> 12) & 15) {
		case 7: count = 1; break;
		case 10: count = 2; break;
		case 6: count = 3; break;
		case 2: count = 4; break;
		default: return false;
		}
		if (w & 0x00800000) {
			unsigned rm = (w >> 16) & 31;
			back = at + (rm == 31 ? count * 16 : xr(st, rm, false));
			write_back = true;
		}
	} else {
		return false;
	}

	if (load && copyin((user_addr_t)at, bytes, count * 16) != 0) {
		return false;
	}
	for (unsigned i = 0; i < count; i++) {
		void *v = &ns->v.q[pair && i ? rt2 : (rt + i) % 32];
		if (load) {
			memcpy(v, bytes + 16 * i, 16);
		} else {
			memcpy(bytes + 16 * i, v, 16);
		}
	}
	if (!load && copyout(bytes, (user_addr_t)at, count * 16) != 0) {
		return false;
	}
	if (write_back) {
		xw(st, rn, true, back);
	}
	return true;
}

/* One instruction at pc. false: not known here. *next: where it goes on. */
static bool
step(arm_saved_state64_t *st, arm_neon_saved_state64_t *ns, uint32_t w, uint64_t pc, uint64_t *next)
{
	const unsigned rd = w & 31, rn = (w >> 5) & 31;
	const bool wide = w >> 31;

	*next = pc + 4;
	switch ((w >> 25) & 15) {                               /* ARM's main groups */
	case 7: case 15:
		return a72_crypto_one(ns, w) || vector_op(ns, w);
	case 6: case 14: case 4: case 12:
		return ((w >> 26) & 1) && vector_memory(st, ns, w);
	case 8: case 9:
		if ((w & 0x9F000000) == 0x90000000) {           /* ADRP */
			int64_t pages = (int64_t)((int32_t)(w << 8) >> 13) * 4 + ((w >> 29) & 3);
			xw(st, rd, false, (pc & ~0xFFFULL) + (uint64_t)(pages * 4096));
			return true;
		}
		if ((w & 0x1F800000) == 0x11000000) {           /* ADD, SUB, ADDS, SUBS with a number */
			uint64_t a = xr(st, rn, true), b = ((w >> 10) & 0xFFF) << ((w >> 22) & 1 ? 12 : 0);
			bool minus = (w >> 30) & 1, flags = (w >> 29) & 1;
			uint64_t r = flags ? add_flags(st, a, minus ? ~b : b, minus, wide) : minus ? a - b : a + b;
			xw(st, rd, !flags, wide ? r : (uint32_t)r);
			return true;
		}
		return false;
	case 5: case 13: {
		const unsigned by = (w >> 10) & 63, kind = (w >> 22) & 3;
		uint64_t a = xr(st, rn, false), b = xr(st, (w >> 16) & 31, false), r;
		bool sum = (w & 0x1F200000) == 0x0B000000;
		if ((!sum && (w & 0x1F000000) != 0x0A000000) || kind == 3 || (!wide && by > 31)) {
			return false;
		}
		if (!wide) {
			a = (uint32_t)a;
			b = (uint32_t)b;
		}
		b = kind == 0 ? b << by : kind == 1 ? b >> by :
		    wide ? (uint64_t)((int64_t)b >> by) : (uint32_t)((int32_t)b >> by);
		if (sum) {                                      /* ADD, SUB, ADDS, SUBS with a register */
			bool minus = (w >> 30) & 1, flags = (w >> 29) & 1;
			r = flags ? add_flags(st, a, minus ? ~b : b, minus, wide) : minus ? a - b : a + b;
		} else {                                        /* AND, ORR (MOV), EOR, and with the register inverted */
			unsigned op = (w >> 29) & 3;
			b = (w >> 21) & 1 ? ~b : b;
			if (op == 3) {
				return false;                   /* ANDS */
			}
			r = op == 0 ? a & b : op == 1 ? a | b : a ^ b;
		}
		xw(st, rd, false, wide ? r : (uint32_t)r);
		return true;
	}
	case 10: case 11:
		if ((w & 0xFF000010) == 0x54000000) {           /* B.cond */
			if (condition(st->cpsr, w & 15)) {
				*next = pc + (uint64_t)((int64_t)((int32_t)(w << 8) >> 13) * 4);
			}
			return true;
		}
		if ((w & 0x7E000000) == 0x34000000) {           /* CBZ, CBNZ */
			uint64_t x = xr(st, rd, false);
			x = wide ? x : (uint32_t)x;
			if ((x == 0) != ((w >> 24) & 1)) {
				*next = pc + (uint64_t)((int64_t)((int32_t)(w << 8) >> 13) * 4);
			}
			return true;
		}
		if ((w & 0xFC000000) == 0x14000000) {           /* B */
			*next = pc + (uint64_t)((int64_t)((int32_t)(w << 6) >> 6) * 4);
			return true;
		}
		return w == 0xD503201F || (w & 0xFFFFFF3F) == 0xD503241F;       /* NOP, BTI */
	default:
		return false;
	}
}

/* The instruction at the saved pc was a crypto instruction and has been done. Leaves the pc at the last one that was done. */
void
a72_run(arm_saved_state_t *ss, arm_neon_saved_state64_t *ns)
{
	arm_saved_state64_t *st = saved_state64(ss);
	uint64_t pc = get_saved_state_pc(ss), next = pc + 4, from = 1;
	uint32_t code[CODE_WORDS];
	unsigned have = 0, done = 0;

	if (!a72_run_on) {
		return;
	}
	while (done < A72_RUN_MAX) {
		uint64_t i = (next - from) / 4;
		if (next < from || i >= have) {                 /* to the end of the page at most: the next one may not be there */
			have = MIN(CODE_WORDS, (unsigned)((PAGE_SIZE - (next & PAGE_MASK)) / 4));
			if ((next & 3) != 0 || copyin((user_addr_t)next, code, have * 4) != 0) {
				break;
			}
			from = next;
			i = 0;
		}
		uint64_t then;
		if (!step(st, ns, code[i], next, &then)) {
			break;
		}
		done++;
		if (then != next + 4) {                         /* the caller adds 4 */
			pc = then - 4;
		} else {
			pc = next;
		}
		next = then;
	}
	if (done != 0) {
		set_saved_state_pc(ss, pc);
		a72_run_counts[0]++;
		a72_run_counts[1] += done;
	}
}
#endif /* BCM2711 */
