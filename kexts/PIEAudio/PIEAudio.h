// SPDX-License-Identifier: BSD-2-Clause
// Between the sound driver (kexts/PIEAudio) and the programs that use it (userland/audio).
#pragma once
#include <stdint.h>

enum {                          // external methods of PIEAudioUserClient, numbers only
	kPIEAudioInfo,          // out: PIEAudioInfo's fields, in this order
	kPIEAudioPosition,      // out: the byte in the ring that is read now, and mach_absolute_time() at that moment
	kPIEAudioRun,           // in: 1 this program plays from now on, 0 it stops (the ring is made silent)
};
struct PIEAudioInfo {
	uint64_t ringBytes;     // the ring, two channels of 32 bits; it is read round and round without an end
	uint64_t range;         // a sample is the time the pin is high in one period, 0...range
	uint64_t silence;       // the sample that is silence
	uint64_t perFrame;      // periods in one frame of 48 kHz
	uint64_t start;         // mach_absolute_time() when byte 0 was read the first time
	uint64_t ticks, per;    // ticks / per: mach_absolute_time() units for one turn of the ring. Exact: both clocks are the same crystal's
	uint64_t dry;           // 1: there is no such hardware (QEMU); only the time passes
};
enum { kPIEAudioInfoCount = 8 };
