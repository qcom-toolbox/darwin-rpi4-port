/*
 * SPDX-License-Identifier: BSD-2-Clause
 * darwin-rpi4 M13 (U4, first step): replaces instructions the Cortex-A72 lacks instead of emulating them.
 *
 * XNU is arm64e: nearly every function ends in RETAB and nearly every call through a pointer is a BLRAA.
 * Each one trapped into the kernel, every time. Most have an equivalent of the same size (a72_equivalent.h),
 * so the first trap writes that into the page and lets the program go on; the place never traps again.
 *
 * Only in the shared cache, where almost all of Apple's code is. Its pages are the file's, in memory once
 * for all programs. They stay clean: a page that is thrown away comes back unchanged from the disk and is
 * replaced again as it runs. Other programs' files are left alone, because whoever reads such a file (to
 * copy it or to check its signature) would see the change.
 * Only instructions that did trap are touched, never data that looks like one.
 * libcorecrypto has to wait: at boot cc_fips_test compares its code with a checksum, and the system restarts
 * if they differ. It is replaced like the rest once that program has ended (kern_exit.c tells).
 *
 * Boot argument a72_patch: 0 = emulate everything, 1 = the shared cache (default), 2 = everywhere, for tests.
 * a72_fast=0: no short way for the programs' own files (a72_fast.s).
 */
#include <arm/pmap/pmap_internal.h>

#if defined(ARM64_BOARD_CONFIG_BCM2711)
#include <mach/shared_region.h>
#include <mach/arm/thread_status.h>
#include <arm/caches_internal.h>
#include <arm64/proc_reg.h>
#include <kern/misc_protos.h>
#include <kern/startup.h>
#include <kern/thread.h>
#include <arm64/a72_equivalent.h>

bool a72_patch(arm_saved_state_t *ss, uint32_t w);
extern bool a72_lse_patch(arm_saved_state_t *ss, uint32_t w);
int a72_report(char *buf, size_t size);

static TUNABLE(uint32_t, a72_patch_mode, "a72_patch", 1);
static uint64_t a72_patched[4];         /* replaced; another CPU was faster; the page had gone; objc_msgSend's lookups */

#define FAST_MAPS 4
/* For a72_fast.s, which knows the offsets. */
struct a72_fast {
	struct {
		uint64_t pa, length, va, unused;
	} map[FAST_MAPS];                               /* the kernel's largest maps of the memory; length 0: none */
	uint64_t cache, cache_length;           /* the shared cache: not there, those are replaced */
	uint64_t unused[6];
	uint64_t counts[4][8];                  /* of each CPU: returns, calls and jumps, others */
};
struct a72_fast a72_fast __attribute__((aligned(64)));
_Static_assert(offsetof(struct a72_fast, counts) == 192, "a72_fast.s");
extern bool a72_memory_map(unsigned int i, uint64_t *pa, uint64_t *length, uint64_t *va);       /* arm_vm_init.c */
static TUNABLE(bool, a72_fast_on, "a72_fast", true);

__startup_func
static void
a72_fast_start(void)
{
	if (a72_fast_on && a72_patch_mode < 2) {
		uint64_t pa, length, va;
		a72_fast.cache = SHARED_REGION_BASE_ARM64;
		a72_fast.cache_length = a72_patch_mode == 1 ? SHARED_REGION_SIZE_ARM64 : 0;
		/* One for each piece of RAM (three on a Pi with 8 GB) and small ones for the kernel's own parts. No program runs yet. */
		for (unsigned int i = 0; a72_memory_map(i, &pa, &length, &va); i++) {
			int k = FAST_MAPS;
			for (; k > 0 && length > a72_fast.map[k - 1].length; k--) {
				if (k < FAST_MAPS) {
					a72_fast.map[k] = a72_fast.map[k - 1];
				}
			}
			if (k < FAST_MAPS) {
				a72_fast.map[k].pa = pa;
				a72_fast.map[k].length = length;
				a72_fast.map[k].va = va;
			}
		}
	}
}
STARTUP(EARLY_BOOT, STARTUP_RANK_MIDDLE, a72_fast_start);

extern bool pie_macos12;                 /* boot argument macos12, osfmk/ipc/ipc_policy.c */
bool a72_crypto_checked;                /* cc_fips_test has ended */
extern uint64_t a72_shared_region_slide(task_t);

bool a72_in_corecrypto(uint64_t pc);

/* Is pc in libcorecrypto? From the list of libraries in the header of the shared cache (dyld_cache_header). */
bool
a72_in_corecrypto(uint64_t pc)
{
	static const char name[] = "/usr/lib/system/libcorecrypto.dylib";
	static uint64_t start, end;
	struct { uint8_t uuid[16]; uint64_t address; uint32_t size, path; } image;
	uint64_t header = SHARED_REGION_BASE_ARM64 + a72_shared_region_slide(current_task()), list[2];
	char path[sizeof(name)];

	if (os_atomic_load(&end, acquire) == 0) {
		if (copyin(header + 0x88, list, sizeof(list)) != 0 || list[1] > 100000) {      /* imagesText: offset, count */
			return true;
		}
		for (uint64_t i = 0; i < list[1]; i++) {
			if (copyin(header + list[0] + i * sizeof(image), &image, sizeof(image)) != 0) {
				return true;
			}
			if (copyin(header + image.path, path, sizeof(path)) == 0 && memcmp(path, name, sizeof(name)) == 0) {
				os_atomic_store(&start, image.address, relaxed);
				os_atomic_store(&end, image.address + image.size, release);
				printf("a72: libcorecrypto at 0x%llx, 0x%x bytes: left alone until cc_fips_test has ended\n",
				    image.address, image.size);
				break;
			}
		}
	}
	pc = pc - header + SHARED_REGION_BASE_ARM64;
	return os_atomic_load(&end, acquire) == 0 || (pc >= os_atomic_load(&start, relaxed) && pc < end);
}

bool
a72_patch(arm_saved_state_t *ss, uint32_t w)
{
	uint64_t pc = get_saved_state_pc(ss);
	uint32_t n;
	pmap_paddr_t pa;
	bool done = false;

	if (a72_patch_mode == 0 || (a72_patch_mode == 1 &&
	    (pc < SHARED_REGION_BASE_ARM64 || pc - SHARED_REGION_BASE_ARM64 >= SHARED_REGION_SIZE_ARM64))) {
		return false;
	}
	n = a72_equivalent(w);
	if (pie_macos12 && (w & 0xFFFFFFE0) == 0xD53B42A0) {    /* its libcorecrypto aborts unless DIT can be switched on */
		n = A72_DIT_ON | (w & 31);
	}
	if (n == 0) {
		if (!a72_is_replacement(w)) {
			return a72_patch_mode == 1 && (os_atomic_load(&a72_crypto_checked, relaxed) || !a72_in_corecrypto(pc)) &&
			       a72_lse_patch(ss, w);            /* an atomic: a72_lse.c */
		}
		os_atomic_inc(&a72_patched[1], relaxed);        /* replaced since this CPU trapped: run it */
		return true;
	}
	if (a72_patch_mode == 1 && !os_atomic_load(&a72_crypto_checked, relaxed) && a72_in_corecrypto(pc)) {
		return false;
	}
	pa = mmu_uvtop(pc);
	if (pa == 0 || !pa_valid(pa)) {
		os_atomic_inc(&a72_patched[2], relaxed);
		return false;
	}
	/* A page is taken from a program only under this lock. So if it is still there now, it stays. */
	pvh_lock(pa_index(pa));
	if (mmu_uvtop(pc) == pa) {
		volatile uint32_t *p = (volatile uint32_t *)phystokv(pa);
		if (*p == w) {
			uint32_t again = a72_msgsend_retry(p, (uint32_t)(((uintptr_t)p & PAGE_MASK) / sizeof(*p)));
			if (again != 0) {
				p[-2] = again;
				CleanPoU_DcacheRegion((vm_offset_t)&p[-2], sizeof(*p));
				InvalidatePoU_IcacheRegion((vm_offset_t)&p[-2], sizeof(*p));
				os_atomic_inc(&a72_patched[3], relaxed);
			}
			*p = n;
			CleanPoU_DcacheRegion((vm_offset_t)p, sizeof(*p));
			InvalidatePoU_IcacheRegion((vm_offset_t)p, sizeof(*p));
			os_atomic_inc(&a72_patched[0], relaxed);
			done = true;
		} else {
			done = *p == n;
		}
	}
	pvh_unlock(pa_index(pa));
	if (!done) {
		os_atomic_inc(&a72_patched[2], relaxed);
	}
	return done;
}

/* sysctl kern.a72: what was emulated since the start, and where the most atomics are (unslid addresses) */
struct sweet_lse_site { uint64_t pc, count; };
#define SWEET_LSE_SITES 512
extern struct sweet_lse_site sweet_lse_sites[SWEET_LSE_SITES];
extern uint64_t sweet_a64e_counts[8], sweet_lse_counts[4], a72_ext_counts[4], a72_lse_counts[4], a72_run_counts[2];

int
a72_report(char *buf, size_t size)
{
	uint64_t *c = sweet_a64e_counts, *l = sweet_lse_counts, *x = a72_ext_counts, last = ~0ULL;
	uint64_t slide = a72_shared_region_slide(current_task());
	int n = scnprintf(buf, size, "replaced %llu late %llu gone %llu msgsend %llu\n"
	    "ret %llu call %llu ldra %llu pac %llu pacga %llu fjcvtzs %llu fcadd %llu other %llu\n"
	    "cas %llu casp %llu ldop %llu ldapr %llu\ncrypto %llu fp16 %llu fcmla %llu unknown %llu\n",
	    a72_patched[0], a72_patched[1], a72_patched[2], a72_patched[3], c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7],
	    l[0], l[1], l[2], l[3], x[0], x[1], x[2], x[3]);

	n += scnprintf(buf + n, size - (size_t)n, "atomics: stubs %llu again %llu no-room %llu not-now %llu\n",
	    a72_lse_counts[0], a72_lse_counts[1], a72_lse_counts[2], a72_lse_counts[3]);
	uint64_t fast[3] = { 0 };
	for (int i = 0; i < 12; i++) {
		fast[i % 3] += a72_fast.counts[i / 3][i % 3];
	}
	n += scnprintf(buf + n, size - (size_t)n, "short way: ret %llu call %llu pac %llu; crypto loops: %llu with %llu instructions\n",
	    fast[0], fast[1], fast[2], a72_run_counts[0], a72_run_counts[1]);

	for (int k = 0; k < 24; k++) {
		int best = -1;
		for (int i = 0; i < SWEET_LSE_SITES; i++) {
			uint64_t v = sweet_lse_sites[i].count;
			if (v < last && (best < 0 || v > sweet_lse_sites[best].count)) {
				best = i;
			}
		}
		if (best < 0 || sweet_lse_sites[best].count == 0) {
			break;
		}
		last = sweet_lse_sites[best].count;
		n += scnprintf(buf + n, size - (size_t)n, "0x%llx %llu\n", sweet_lse_sites[best].pc - slide, last);
	}
	return n;
}
#endif /* BCM2711 */
