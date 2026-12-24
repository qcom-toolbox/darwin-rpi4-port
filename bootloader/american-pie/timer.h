/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef PIEBOOT_TIMER_H
#define PIEBOOT_TIMER_H
#include <stdint.h>
#include "fdt.h"

/*
 * BCM2711: let the CPUs' counter tick at 24 MHz instead of 54 MHz, the rate of
 * every Apple chip that XNU's programs are written for. The new rate is
 * measured with the chip's own 1 MHz timer; if it is not right, the old setting
 * comes back. Returns 24000000, or 0 if the counter keeps its rate.
 *
 * CNTFRQ_EL0 still says 54 MHz (only EL3 may write it): waits that are computed
 * from it take 2.25 times as long after this.
 */
uint32_t timer_set_24mhz(const struct fdt *fdt);
#endif
