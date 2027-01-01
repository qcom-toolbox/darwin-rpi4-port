/*
 * SPDX-License-Identifier: BSD-2-Clause
 * darwin-rpi4: atomic instructions of the shared cache run in the program instead of in the kernel.
 *
 * Measured on the Pi 4 (2026-12-25): 500 million traps in the first eight minutes, about 1 us each, two thirds of them
 * for CAS, SWP and LDADD: malloc, retain and release, os_unfair_lock. No single instruction of ARMv8.0 does the same,
 * so a72_equivalent.h does not help. Here the first trap writes a substitute routine (a72_stub.h) into unused room
 * near the instruction, and replaces the instruction by a branch to it.
 *
 * The room: libraries in the shared cache start at multiples of 4 KB, what is left behind each one is zero and
 * belongs to nobody (XNU 26.5: 7.5 MB in all). It is mapped as code wherever the library is.
 * XNU 12's list of libraries has their sizes in whole pages, and its linker put the unused room in front: between a
 * library's load commands and its code (12.6: 12.3 MB in all). Where that is stands in each library's own header. It
 * is read when the gap is first needed, because 2274 headers would be 2274 places on the disk.
 *
 * Like the replaced instructions the stubs are only in memory. A page that is thrown away comes back from the disk
 * without them: then the branch leads to zeros, which trap, and a72_lse_patch() writes the same stub again. That is
 * what the list of places is for. Everything in it is relative to the start of the shared cache, so it holds for
 * every slide.
 *
 * Boot argument a72_lse=0 turns it off. sysctl kern.a72 shows the numbers.
 */
#include <arm/pmap/pmap_internal.h>

#if defined(ARM64_BOARD_CONFIG_BCM2711)
#include <mach/shared_region.h>
#include <arm/caches_internal.h>
#include <kern/kalloc.h>
#include <kern/locks.h>
#include <kern/misc_protos.h>
#include <kern/startup.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <mach-o/loader.h>
#include <arm64/a72_stub.h>

bool a72_lse_patch(arm_saved_state_t *ss, uint32_t w);
uint64_t a72_lse_counts[4];             /* stubs made; written again; no room; not now (page gone, other cache) */

extern uint64_t a72_shared_region_slide(task_t);
extern bool a72_restartable(task_t, uint64_t pc);
extern bool a72_in_corecrypto(uint64_t pc), a72_crypto_checked;

#define REACH    ((128u << 20) / 4 - 4096)      /* of a branch, in instructions, with some to spare */
#define PER_PAGE (PAGE_SIZE / (4 * A72_STUB_WORDS))

struct place { uint32_t at, w; };                               /* the instruction that a stub stands for */
struct gap {
	uint32_t at;                    /* in instructions from the start of the cache */
	uint16_t slots, used;
	bool in_front;                  /* in front of the code of the library at "at", and not looked at yet */
	struct place *places;           /* with the first stub */
};

static TUNABLE(bool, a72_lse_on, "a72_lse", true);
static LCK_GRP_DECLARE(a72_lse_group, "a72_lse");
static LCK_MTX_DECLARE(a72_lse_lock, &a72_lse_group);
static struct gap *gaps;
static uint32_t gap_count;
static uint8_t cache_uuid[16];
static bool cache_read;

static int
by_address(const void *a, const void *b)
{
	uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
	return x < y ? -1 : x > y;
}

/* Finds the gaps. header: where the shared cache of the current task starts. */
static void
read_cache(uint64_t header)
{
	struct { uint8_t uuid[16]; uint64_t address; uint32_t size, path; } *image;     /* dyld_cache_image_text_info */
	struct { uint64_t start, end; } *range;
	uint64_t list[2];
	uint32_t n = 0, total = 0, in_front = 0;

	cache_read = true;
	if (copyin(header + 0x58, cache_uuid, sizeof(cache_uuid)) != 0 ||
	    copyin(header + 0x88, list, sizeof(list)) != 0 || list[1] < 2 || list[1] > 20000) {
		return;
	}
	vm_size_t images = (vm_size_t)list[1] * sizeof(*image), ranges = (vm_size_t)list[1] * sizeof(*range);
	image = kalloc_data(images, Z_WAITOK);
	range = kalloc_data(ranges, Z_WAITOK);
	gaps = kalloc_type(struct gap, (size_t)list[1], Z_WAITOK | Z_ZERO);
	if (image != NULL && range != NULL && gaps != NULL && copyin(header + list[0], image, images) == 0) {
		for (uint64_t i = 0; i < list[1]; i++) {
			range[i].start = image[i].address - SHARED_REGION_BASE_ARM64;
			range[i].end = range[i].start + image[i].size;
		}
		qsort(range, (size_t)list[1], sizeof(*range), by_address);
		for (uint64_t i = 0; i + 1 < list[1]; i++) {
			uint64_t start = (range[i].end + 7) & ~7ULL, end = range[i + 1].start;
			if (range[i].start >> 34) {
				continue;
			}
			if (range[i].end > end || end - start >= 16384 || end - start < 4 * A72_STUB_WORDS) {
				gaps[n].at = (uint32_t)(range[i].start / 4);    /* none, or the end of a part of the cache */
				gaps[n++].in_front = true;
				in_front++;
				continue;
			}
			gaps[n].at = (uint32_t)(start / 4);
			gaps[n].slots = (uint16_t)((end - start) / (4 * A72_STUB_WORDS));
			total += gaps[n++].slots;
		}
		gap_count = n;
		printf("a72: %u gaps in the shared cache, room for %u atomics, and %u libraries to look into\n",
		    n - in_front, total, in_front);
	}
	kfree_data(image, images);
	kfree_data(range, ranges);
}

/* Looks into a library: how much room is there between its load commands and its code? None: slots stays 0. */
static void
look_in_front(uint64_t header, struct gap *g)
{
	struct mach_header_64 mh;
	struct segment_command_64 text;
	struct section_64 section;
	uint64_t library = header + (uint64_t)g->at * 4, command = library + sizeof(mh), code = UINT64_MAX, start;

	if (!os_atomic_load(&a72_crypto_checked, relaxed) && a72_in_corecrypto(library)) {
		return;                                         /* cc_fips_test reads it: look again later */
	}
	if (copyin(library, &mh, sizeof(mh)) != 0) {
		return;
	}
	g->in_front = false;
	if (mh.magic != MH_MAGIC_64 || mh.sizeofcmds > 65536) {
		return;
	}
	start = (command + mh.sizeofcmds + 7) & ~7ULL;
	for (uint32_t i = 0; i < mh.ncmds && command + sizeof(text) <= start; i++, command += text.cmdsize) {
		if (copyin(command, &text, sizeof(text)) != 0 || text.cmdsize < 8) {
			return;
		}
		if (text.cmd == LC_SEGMENT_64 && strncmp(text.segname, "__TEXT", sizeof(text.segname)) == 0) {
			for (uint32_t k = 0; k < text.nsects && k < 64; k++) {
				if (copyin(command + sizeof(text) + k * sizeof(section), &section, sizeof(section)) != 0) {
					return;
				}
				code = MIN(code, section.addr - SHARED_REGION_BASE_ARM64 + header);
			}
			break;
		}
	}
	if (code == UINT64_MAX || code < start + 4 * A72_STUB_WORDS || code - start > (1u << 20)) {
		return;
	}
	g->at = (uint32_t)((start - header) / 4);
	g->slots = (uint16_t)MIN((code - start) / (4 * A72_STUB_WORDS), UINT16_MAX);
}

/* Replaces one instruction of the current task's shared cache: true if the new one stands there afterwards. */
static bool
replace(uint64_t va, uint32_t from, uint32_t to)
{
	uint32_t now;
	bool done = false;

	for (int tries = 0; tries < 3 && !done; tries++) {
		if (copyin_atomic32(va, &now) != 0) {           /* brings the page */
			return false;
		}
		pmap_paddr_t pa = mmu_uvtop(va);
		if (pa == 0 || !pa_valid(pa)) {
			continue;
		}
		/* A page is taken from a program only under this lock. So if it is still there now, it stays. */
		pvh_lock(pa_index(pa));
		if (mmu_uvtop(va) == pa) {
			volatile uint32_t *p = (volatile uint32_t *)phystokv(pa);
			if (*p == from && from != to) {
				*p = to;
				CleanPoU_DcacheRegion((vm_offset_t)p, sizeof(*p));
				InvalidatePoU_IcacheRegion((vm_offset_t)p, sizeof(*p));
			}
			done = *p == to;
			now = *p;
		}
		pvh_unlock(pa_index(pa));
		if (!done && now != from) {
			return false;                           /* something else is there: leave it */
		}
	}
	return done;
}

/* Writes the stub of a place. From the last instruction to the first: who comes too early meets a zero, and traps. */
static bool
write_stub(uint64_t header, struct gap *g, uint32_t slot, struct place *p)
{
	uint32_t code[A72_STUB_WORDS];
	uint64_t at = header + ((uint64_t)g->at + slot * A72_STUB_WORDS) * 4;
	unsigned n = a72_stub(p->w, header + (uint64_t)p->at * 4, at, code);

	for (unsigned i = n; i-- > 0;) {
		if (!replace(at + 4 * i, 0, code[i])) {
			return false;
		}
	}
	return n != 0;
}

/* A program has trapped at an instruction w. true: go on there, it will not trap again. */
bool
a72_lse_patch(arm_saved_state_t *ss, uint32_t w)
{
	uint64_t pc = get_saved_state_pc(ss), header;
	uint8_t uuid[16];
	bool done = false;
	uint32_t at, low, high;

	if (!a72_lse_on || pc < SHARED_REGION_BASE_ARM64 || pc - SHARED_REGION_BASE_ARM64 >= SHARED_REGION_SIZE_ARM64) {
		return false;
	}
	if ((w & 0xFC000000) == 0x14000000) {
		return true;                                    /* replaced since this CPU trapped */
	}
	if (w != 0 && !a72_stub_possible(w)) {
		return false;
	}
	if (a72_restartable(current_task(), pc)) {
		return false;                                   /* the kernel has to know when a thread is in there */
	}
	header = SHARED_REGION_BASE_ARM64 + a72_shared_region_slide(current_task());
	if (pc < header) {
		return false;
	}
	at = (uint32_t)((pc - header) / 4);

	lck_mtx_lock(&a72_lse_lock);
	if (!cache_read) {
		read_cache(header);
	}
	if (gap_count == 0 || copyin(header + 0x58, uuid, sizeof(uuid)) != 0 || memcmp(uuid, cache_uuid, sizeof(uuid)) != 0) {
		goto out;                                       /* another shared cache, such as DriverKit's */
	}
	/* high: the first gap behind this place; low - 1: the last one before it */
	for (low = 0, high = gap_count; low < high;) {
		uint32_t middle = (low + high) / 2;
		if (gaps[middle].at <= at) {
			low = middle + 1;
		} else {
			high = middle;
		}
	}
	if (w == 0) {                                           /* in a gap: a stub that has gone with its page? */
		if (low > 0) {
			struct gap *g = &gaps[low - 1];
			uint32_t slot = (at - g->at) / A72_STUB_WORDS;
			if (slot < g->used && g->places[slot].w != 0) {
				done = write_stub(header, g, slot, &g->places[slot]);
				a72_lse_counts[1] += done;
			}
		}
		goto out;
	}
	for (;;) {                                              /* the nearest gap with room, or with this place's stub */
		uint32_t down = low > 0 ? at - gaps[low - 1].at : UINT32_MAX;
		uint32_t up = high < gap_count ? gaps[high].at - at : UINT32_MAX, slot;
		struct gap *g;

		if (down > REACH && up > REACH) {
			a72_lse_counts[2]++;
			break;
		}
		g = down < up ? &gaps[--low] : &gaps[high++];
		if (g->in_front) {
			look_in_front(header, g);
		}
		for (slot = 0; slot < g->used && g->places[slot].at != at; slot++) {
		}
		if (slot == g->slots) {
			continue;
		}
		if (g->places == NULL && (g->places = kalloc_data(g->slots * sizeof(struct place), Z_WAITOK | Z_ZERO)) == NULL) {
			break;
		}
		struct place *p = &g->places[slot];
		if (slot == g->used) {
			p->at = at;
			p->w = w;
			g->used++;
			a72_lse_counts[0]++;
		} else if (p->w != w) {
			break;
		}
		uint64_t stub = header + ((uint64_t)g->at + slot * A72_STUB_WORDS) * 4;
		done = write_stub(header, g, slot, p) && replace(pc, w, a72_branch(pc, stub));
		break;
	}
out:
	if (!done) {
		a72_lse_counts[3]++;
	}
	lck_mtx_unlock(&a72_lse_lock);
	return done;
}
#endif /* BCM2711 */
