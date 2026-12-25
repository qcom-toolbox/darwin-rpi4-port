// SPDX-License-Identifier: BSD-2-Clause
// Objective-C's basic types, written for this project.
#pragma once
#include <CoreFoundation/CFAvailability.h>
typedef long NSInteger;
typedef unsigned long NSUInteger;
typedef bool BOOL;
#define YES ((BOOL)1)
#define NO ((BOOL)0)
#define NS_ENUM(type, name) CF_ENUM(type, name)
#ifndef nil
#define nil ((id)0)
#endif
@class Protocol;
