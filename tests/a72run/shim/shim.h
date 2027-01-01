/* SPDX-License-Identifier: BSD-2-Clause
 * Just enough of xnu's headers to build a72_ext.c and a72_run.c as a Linux program. */
#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define ARM64_BOARD_CONFIG_BCM2711 1
#define PAGE_SIZE 4096u
#define PAGE_MASK 4095u
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define TUNABLE(type, name, arg, value) type name = (value)
#define os_atomic_load(p, order) __atomic_load_n(p, __ATOMIC_ACQUIRE)
#define os_atomic_store(p, v, order) __atomic_store_n(p, v, __ATOMIC_RELEASE)
#define PSR64_NZCV_MASK 0xf0000000u
typedef uint64_t user_addr_t;
typedef unsigned __int128 uint128_t;
typedef struct { uint64_t x[29], fp, lr, sp, pc; uint32_t cpsr, reserved; uint64_t far, esr; } arm_saved_state64_t;
typedef struct { arm_saved_state64_t ss_64; } arm_saved_state_t;
typedef struct { union { uint128_t q[32]; } v; uint32_t fpsr, fpcr; } arm_neon_saved_state64_t;
typedef struct { arm_neon_saved_state64_t ns_64; } arm_neon_saved_state_t;
struct thread { struct { arm_neon_saved_state_t *uNeon; } machine; };
typedef struct thread *thread_t;
extern struct thread the_thread;
#define current_thread() (&the_thread)
static inline arm_saved_state64_t *saved_state64(arm_saved_state_t *s) { return &s->ss_64; }
static inline uint64_t get_saved_state_pc(const arm_saved_state_t *s) { return s->ss_64.pc; }
static inline void set_saved_state_pc(arm_saved_state_t *s, uint64_t pc) { s->ss_64.pc = pc; }
int copyin(user_addr_t from, void *to, size_t n);
int copyout(const void *from, user_addr_t to, size_t n);
