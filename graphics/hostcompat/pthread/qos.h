/* SPDX-License-Identifier: BSD-2-Clause */
#pragma once
#include <pthread.h>
/* Stand-in for the tests on the PC: threads have no quality of service there. */
typedef unsigned qos_class_t;
#define QOS_CLASS_USER_INTERACTIVE 0x21
#define QOS_CLASS_USER_INITIATED 0x19
#define QOS_CLASS_DEFAULT 0x15
#define QOS_CLASS_UTILITY 0x11
#define QOS_CLASS_BACKGROUND 0x09
#define QOS_CLASS_UNSPECIFIED 0
static inline int pthread_set_qos_class_self_np(qos_class_t c, int r) { (void)c; (void)r; return 0; }
static inline int pthread_attr_set_qos_class_np(pthread_attr_t *a, qos_class_t c, int r) { (void)a; (void)c; (void)r; return 0; }
static inline qos_class_t qos_class_self(void) { return QOS_CLASS_DEFAULT; }
