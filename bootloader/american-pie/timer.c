/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * The rate of the Pi 4's CPU counter.
 *
 * Swift's runtime turns the deadline of a Task.sleep into counter ticks with a
 * fixed factor of 3/125 (_swift_dispatchEnqueueWithDeadline in XNU 26.5's
 * libswift_Concurrency.dylib), so for 24 MHz, whatever mach_timebase_info says.
 * With 54 MHz every deadline is in the past: sleeps and timeouts end at once.
 *
 * ARM_LOCAL's prescaler: counter = crystal * value / 2^31. The firmware's
 * armstub8.S writes 0x80000000 (54 MHz); Circle (rsta2, lib/sysinit.cpp) gets
 * 1 MHz on the Pi 4 with 39768216.
 */
#include "timer.h"
#include "lib.h"

#define LOCAL_PRESCALER         0x08
#define SYSTIMER_CLO            0x04            /* counts microseconds */
#define CRYSTAL_HZ              54000000ull
#define WANTED_HZ               24000000ull
#define PRESCALER_24MHZ         ((uint32_t)(((WANTED_HZ << 31) + CRYSTAL_HZ / 2) / CRYSTAL_HZ))
#define MEASURE_US              10000u

static volatile uint32_t *
reg(const struct fdt *fdt, const char *compatible, uint64_t offset)
{
	struct fdt_node *n = fdt_find_compatible(fdt->root, compatible);
	uint64_t pa, size;

	return n && fdt_reg(n, 0, &pa, &size) ? (volatile uint32_t *)(uintptr_t)(pa + offset) : NULL;
}

/* Counter ticks in MEASURE_US microseconds; 0 if the microsecond timer stands still. */
static uint64_t
ticks(volatile uint32_t *us)
{
	uint64_t begin = read_cntpct(), limit = CRYSTAL_HZ;
	uint32_t from = *us;

	while (*us == from) {           /* start at the beginning of a microsecond */
		if (read_cntpct() - begin > limit) {
			return 0;
		}
	}
	from = *us;
	begin = read_cntpct();
	while (*us - from < MEASURE_US) {
		if (read_cntpct() - begin > limit) {
			return 0;
		}
	}
	return read_cntpct() - begin;
}

uint32_t
timer_set_24mhz(const struct fdt *fdt)
{
	const uint64_t want = WANTED_HZ / 1000000 * MEASURE_US;

	if (!fdt_is_compatible(fdt->root, "brcm,bcm2711") || read_cntfrq() != CRYSTAL_HZ) {
		return 0;
	}
	volatile uint32_t *prescaler = reg(fdt, "brcm,bcm2836-l1-intc", LOCAL_PRESCALER);
	volatile uint32_t *us = reg(fdt, "brcm,bcm2835-system-timer", SYSTIMER_CLO);
	if (!prescaler || !us) {
		return 0;
	}
	uint32_t old = *prescaler;
	uint64_t before = ticks(us);
	*prescaler = PRESCALER_24MHZ;
	dsb_sy();
	uint64_t after = ticks(us);
	bool good = after > want - want / 50 && after < want + want / 50;       /* 2 %: QEMU's 24 MHz are 24.4 */
	if (!good) {
		*prescaler = old;
		dsb_sy();
	}
	printf("pieboot: CPU counter: %lu ticks in 10 ms, with prescaler 0x%x (was 0x%x) %lu: %s\n", before,
	    PRESCALER_24MHZ, old, after, good ? "24 MHz" : "not 24 MHz, set back");
	return good ? (uint32_t)WANTED_HZ : 0;
}
