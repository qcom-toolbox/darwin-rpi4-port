// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2027 The darwin-rpi4-port authors
//
// What a Bluetooth keyboard or mouse sends, as keys and movement. The device says in its report descriptor (USB HID 1.11,
// section 6.2.2) which bits of its reports mean what. The results go the way of a USB keyboard's: PIEInputUsage takes one key,
// button or movement, PIEInputSync ends a report.
#include "PIEBluetoothHID.h"
#ifdef KERNEL
#include <IOKit/IOLib.h>
#define NEW(type)       IOMallocType(type)
#define DELETE(p)       IOFreeType(p, PIEBluetoothHID)
#else                   // tests/bluetooth/hid.cpp
#include <stdlib.h>
#define NEW(type)       static_cast<type *>(calloc(1, sizeof(type)))
#define DELETE(p)       free(p)
#endif

extern void PIEInputUsage(uint32_t usage, int32_t value);       // in the kernel: PIEBluetoothHCI.cpp asks it
extern void PIEInputSync(void);

namespace hid {
constexpr uint32_t kDesktop = 1, kKeys = 7, kButtons = 9, kX = 1 << 16 | 0x30, kY = 1 << 16 | 0x31, kWheel = 1 << 16 | 0x38;
constexpr uint32_t kConstant = 1, kVariable = 2, kRelative = 4;                         // flags of a field
constexpr unsigned kFields = 48, kRanges = 16, kArray = 32, kReports = 16;

struct Range { uint32_t low, high; };
struct Field {
	uint32_t bit, count;            // where it begins in the report, how many values
	int32_t low, high;              // smallest and largest value
	uint8_t report, flags, size, ranges;
	Range range[kRanges];
	uint32_t held[kArray];          // array: the keys of the last report
};

int32_t
extended(uint32_t v, unsigned bits)
{
	return bits == 0 || bits >= 32 ? int32_t(v) : int32_t((v ^ 1u << (bits - 1)) - (1u << (bits - 1)));
}

uint32_t
usageAt(const Field &f, uint32_t index)
{
	uint32_t last = 0;
	for (unsigned r = 0; r < f.ranges; r++) {
		uint32_t n = f.range[r].high - f.range[r].low + 1;
		if (index < n) { return f.range[r].low + index; }
		index -= n; last = f.range[r].high;
	}
	return f.flags & kVariable ? last : 0;                                          // more values than usages: the last one counts on
}

uint32_t
bits(const uint8_t *data, uint32_t length, uint32_t at, unsigned size)
{
	uint32_t v = 0;
	for (unsigned i = 0; i < size; i++, at++) {
		if (at / 8 < length && data[at / 8] >> (at % 8) & 1) { v |= 1u << i; }
	}
	return v;
}
}
using namespace hid;

struct PIEBluetoothHID { Field field[kFields]; unsigned fields; bool numbered; };

PIEBluetoothHID *
PIEBluetoothHIDCreate(const uint8_t *d, uint32_t length)
{
	struct State { uint32_t page, size, count, report; int32_t low, high; } g = {}, saved[4] = {};
	struct { uint32_t report, bits; } place[kReports] = {};
	Range range[kRanges] = {};
	unsigned depth = 0, places = 0, ranges = 0;
	uint32_t first = 0;
	auto *h = NEW(PIEBluetoothHID);
	if (!h) { return nullptr; }
	for (uint32_t i = 0; i < length;) {
		uint8_t head = d[i++];
		unsigned bytes = (head & 3) == 3 ? 4 : head & 3, type = head >> 2 & 3, tag = head >> 4;
		if (head == 0xfe) { if (i >= length) { break; } i += 2u + d[i]; continue; }     // a long item, nobody uses them
		if (bytes > length - i) { break; }
		uint32_t u = 0;
		for (unsigned b = 0; b < bytes; b++) { u |= uint32_t(d[i + b]) << 8 * b; }
		i += bytes;
		uint32_t usage = bytes == 4 ? u : g.page << 16 | u;
		if (type == 1) {
			switch (tag) {
			case 0: g.page = u; break;
			case 1: g.low = extended(u, bytes * 8); break;
			case 2: g.high = g.low < 0 ? extended(u, bytes * 8) : int32_t(u); break;
			case 7: g.size = u; break;
			case 8: g.report = u; h->numbered = true; break;
			case 9: g.count = u; break;
			case 10: if (depth < 4) { saved[depth++] = g; } break;
			case 11: if (depth > 0) { g = saved[--depth]; } break;
			}
			continue;
		}
		if (type == 2) {
			if (tag == 1) { first = usage; }
			else if ((tag == 0 || tag == 2) && ranges < kRanges && (tag == 0 || first <= usage)) { range[ranges++] = { tag == 0 ? usage : first, usage }; }
			continue;
		}
		if (type == 0 && tag == 8) {                                            // Input
			unsigned p = 0;
			while (p < places && place[p].report != g.report) { p++; }
			if (p == kReports || g.size > 32 || g.count > 4096) { break; }
			if (p == places) { place[places++].report = g.report; }
			uint32_t page = ranges ? range[0].low >> 16 : 0;
			bool wanted = page == kKeys || page == kButtons || (page == kDesktop && (u & kVariable) && (u & kRelative));
			if (wanted && !(u & kConstant) && g.size && g.count && h->fields < kFields && ((u & kVariable) || g.count <= kArray)) {
				Field &f = h->field[h->fields++];
				f.bit = place[p].bits; f.count = g.count; f.low = g.low; f.high = g.high;
				f.report = uint8_t(g.report); f.flags = uint8_t(u); f.size = uint8_t(g.size); f.ranges = uint8_t(ranges);
				for (unsigned r = 0; r < ranges; r++) { f.range[r] = range[r]; }
			}
			place[p].bits += g.size * g.count;
		}
		ranges = 0; first = 0;
	}
	if (!h->fields) { DELETE(h); return nullptr; }
	return h;
}

void
PIEBluetoothHIDReport(PIEBluetoothHID *h, const uint8_t *data, uint32_t length)
{
	uint8_t report = 0;
	bool any = false;
	if (h->numbered) {
		if (!length) { return; }
		report = *data++; length--;
	}
	for (unsigned i = 0; i < h->fields; i++) {
		Field &f = h->field[i];
		if (f.report != report || (f.bit + f.size * f.count + 7) / 8 > length) { continue; }    // a shortened report says nothing about it
		any = true;
		uint32_t now[kArray] = {};
		bool full = false;
		for (uint32_t k = 0; k < f.count; k++) {
			uint32_t raw = bits(data, length, f.bit + k * f.size, f.size);
			int32_t v = f.low < 0 ? extended(raw, f.size) : int32_t(raw);
			if (f.flags & kVariable) {
				uint32_t u = usageAt(f, k);
				if (u >> 16 != kDesktop || u == kX || u == kY || u == kWheel) { PIEInputUsage(u, v); }
			} else if (v >= f.low && v <= f.high) {
				now[k] = usageAt(f, uint32_t(v - f.low));
				full |= now[k] > (kKeys << 16) && now[k] <= (kKeys << 16 | 3);  // "too many keys at once": the last report stays valid
			}
		}
		if (f.flags & kVariable || full) { continue; }
		for (uint32_t k = 0; k < f.count; k++) {
			bool still = false;
			for (uint32_t j = 0; j < f.count; j++) { still |= now[j] == f.held[k]; }
			if (f.held[k] && !still) { PIEInputUsage(f.held[k], 0); }
		}
		for (uint32_t k = 0; k < f.count; k++) {
			if (now[k] & 0xffff) { PIEInputUsage(now[k], 1); }
			f.held[k] = now[k] & 0xffff ? now[k] : 0;
		}
	}
	if (any) { PIEInputSync(); }
}

void
PIEBluetoothHIDDestroy(PIEBluetoothHID *h)
{
	bool keys = false, buttons = false;
	for (unsigned i = 0; i < h->fields; i++) { keys |= h->field[i].range[0].low >> 16 == kKeys; buttons |= h->field[i].range[0].low >> 16 == kButtons; }
	for (uint32_t u = 1; keys && u < 256; u++) { PIEInputUsage(kKeys << 16 | u, 0); }
	for (uint32_t u = 1; buttons && u <= 8; u++) { PIEInputUsage(kButtons << 16 | u, 0); }
	PIEInputSync();
	DELETE(h);
}
