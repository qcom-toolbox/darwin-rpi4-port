/*
 * SPDX-License-Identifier: BSD-2-Clause
 * darwin-rpi4 M14: what are the CPUs doing? A sampling profiler for the running system, off unless asked for.
 *
 *   sysctl kern.pieprof=500          every CPU notes every 500 microseconds what the clock interrupted; 0 stops
 *   sysctl -b kern.pieprof_data      the notes so far, for tools/pieprof.py on the PC; starting again drops them
 *
 * A note has the process, the CPU, the interrupted instruction, and up to 14 callers in the kernel. Where the kernel
 * runs with interrupts off, the note says where they went on again: a little late, not wrong by much.
 * The first 16384 notes are kept, 2 MB, allocated at the first use. Kernel addresses are given as in the kernel file.
 */
#include <pexpert/arm64/board_config.h>

#if defined(ARM64_BOARD_CONFIG_BCM2711)
#include <arm/cpu_data_internal.h>
#include <arm/machine_routines.h>
#include <arm64/proc_reg.h>
#include <kern/clock.h>
#include <kern/kalloc.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <kern/timer_call.h>
#include <mach/arm/thread_status.h>
#include <sys/errno.h>

extern int proc_pid(void *);
int a72_prof_set(uint32_t us);
uint32_t a72_prof_get(void);
const void *a72_prof_notes(size_t *size);

enum { kNotes = 16384, kFrames = 14 };
struct note {
	int32_t  pid;
	uint8_t  cpu, user, frames, idle;
	uint64_t pc, callers[kFrames];
};

static struct note *notes;
static uint32_t taken;                  /* goes on counting when they are full */
static uint32_t period;                 /* in microseconds; 0: off */
static uint64_t interval;
static struct timer_call timers[MAX_CPUS];
static bool ready;

static void
a72_prof_tick(__unused timer_call_param_t p0, __unused timer_call_param_t p1)
{
	const int cpu = cpu_number();

	if (os_atomic_load(&period, acquire) == 0) {
		return;
	}
	arm_saved_state_t *s = getCpuDatap()->cpu_int_state;
	uint32_t i = os_atomic_inc_orig(&taken, relaxed);
	if (i < kNotes && s != NULL) {
		struct note *n = &notes[i];
		thread_t t = current_thread();
		void *p = get_bsdtask_info(get_threadtask(t));

		n->user = PSR64_IS_USER(get_saved_state_cpsr(s)) ? 1 : 0;
		n->idle = (t->state & TH_IDLE) != 0;
		n->cpu = (uint8_t)cpu;
		n->pid = p != NULL ? proc_pid(p) : 0;
		n->pc = n->user ? get_saved_state_pc(s) : VM_KERNEL_UNSLIDE(get_saved_state_pc(s));
		n->callers[0] = n->user ? get_saved_state_lr(s) : VM_KERNEL_UNSLIDE(get_saved_state_lr(s));
		n->frames = 1;
		/* The callers from the frame records, only inside this thread's own kernel stack. */
		const uint64_t low = t->kernel_stack, high = low + kernel_stack_size;
		uint64_t fp = n->user ? 0 : get_saved_state_fp(s);
		while (n->frames < kFrames && low != 0 && fp >= low && fp + 16 <= high && (fp & 7) == 0) {
			const uint64_t up = ((uint64_t *)fp)[0], lr = ((uint64_t *)fp)[1];
			n->callers[n->frames++] = VM_KERNEL_UNSLIDE(lr);
			if (up <= fp) {
				break;
			}
			fp = up;
		}
		/* What the program was doing: the last place, in an odd address so that it is not taken for a caller. */
		if (!n->user && t->machine.upcb != NULL && n->frames < kFrames) {
			n->callers[kFrames - 1] = get_saved_state_pc(t->machine.upcb) | 1;
		}
	}
	timer_call_enter1(&timers[cpu], NULL, mach_absolute_time() + interval, TIMER_CALL_SYS_CRITICAL | TIMER_CALL_LOCAL);
}

static void
a72_prof_start(__unused void *arg)
{
	timer_call_enter1(&timers[cpu_number()], NULL, mach_absolute_time() + interval, TIMER_CALL_SYS_CRITICAL | TIMER_CALL_LOCAL);
}

/* 0, or an errno. For a72_prof_sysctl.c: osfmk's and bsd's headers do not go together in one file. */
int
a72_prof_set(uint32_t us)
{
	if (us != 0 && (us < 100 || us > 100000)) {
		return EINVAL;
	}
	if (os_atomic_xchg(&period, 0, acq_rel) != 0) {
		for (int i = 0; i < MAX_CPUS; i++) {
			timer_call_cancel(&timers[i]);
		}
		delay(1000);                    /* a tick that was under way has seen the 0 */
	}
	if (us == 0) {
		return 0;
	}
	if (!ready) {
		notes = kalloc_data(kNotes * sizeof(struct note), Z_WAITOK | Z_ZERO);
		if (notes == NULL) {
			return ENOMEM;
		}
		for (int i = 0; i < MAX_CPUS; i++) {
			timer_call_setup(&timers[i], a72_prof_tick, NULL);
		}
		ready = true;
	}
	clock_interval_to_absolutetime_interval(us, NSEC_PER_USEC, &interval);
	os_atomic_store(&taken, 0, relaxed);
	os_atomic_store(&period, us, release);
	cpu_broadcast_xcall_simple(TRUE, a72_prof_start, NULL);
	return 0;
}

uint32_t
a72_prof_get(void)
{
	return period;
}

const void *
a72_prof_notes(size_t *size)
{
	*size = ready ? MIN(os_atomic_load(&taken, relaxed), kNotes) * sizeof(struct note) : 0;
	return notes;
}
#endif /* ARM64_BOARD_CONFIG_BCM2711 */
