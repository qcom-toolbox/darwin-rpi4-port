// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2027 The darwin-rpi4-port authors
//
// Checks the report parser of the Bluetooth driver on any computer:
//   c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -o /tmp/hid tests/bluetooth/hid.cpp && /tmp/hid
#include <stdio.h>
#include <string>
#include <vector>
#include "../../kexts/PIEBluetooth/PIEBluetoothHID.cpp"

static std::string got;
void PIEInputUsage(uint32_t usage, int32_t value) { char t[40]; snprintf(t, sizeof(t), "%x:%x=%d ", usage >> 16, usage & 0xffff, value); got += t; }
void PIEInputSync() { got += "."; }

using Bytes = std::vector<uint8_t>;
static int failed;
static void
expect(const char *what, const std::string &want)
{
	bool ok = got == want;
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) { printf("   got  %s\n   want %s\n", got.c_str(), want.c_str()); failed++; }
	got.clear();
}
static void send(PIEBluetoothHID *h, const Bytes &b) { PIEBluetoothHIDReport(h, b.data(), uint32_t(b.size())); }

int
main()
{
	// A keyboard as most Bluetooth ones are: report 1 with 8 modifiers, a free byte, 5 lights (output), 6 keys; report 2 with volume keys.
	const Bytes keyboard = { 0x05,1,0x09,6,0xa1,1,0x85,1,0x05,7,0x19,0xe0,0x29,0xe7,0x15,0,0x25,1,0x75,1,0x95,8,0x81,2,0x95,1,0x75,8,0x81,1,
	    0x95,5,0x75,1,0x05,8,0x19,1,0x29,5,0x91,2,0x95,1,0x75,3,0x91,1,0x95,6,0x75,8,0x15,0,0x26,0xff,0,0x05,7,0x19,0,0x2a,0xff,0,0x81,0,0xc0,
	    0x05,0x0c,0x09,1,0xa1,1,0x85,2,0x15,0,0x25,1,0x75,1,0x95,2,0x09,0xe9,0x09,0xea,0x81,2,0x95,6,0x81,1,0xc0 };
	auto *k = PIEBluetoothHIDCreate(keyboard.data(), uint32_t(keyboard.size()));
	const std::string none = "7:e0=0 7:e1=0 7:e2=0 7:e3=0 7:e4=0 7:e5=0 7:e6=0 7:e7=0 ", shift = "7:e0=0 7:e1=1 7:e2=0 7:e3=0 7:e4=0 7:e5=0 7:e6=0 7:e7=0 ";
	send(k, { 1, 2, 0, 4, 0, 0, 0, 0, 0 }); expect("shift and A down", shift + "7:4=1 .");
	send(k, { 1, 2, 0, 4, 5, 0, 0, 0, 0 }); expect("B as well, A stays", shift + "7:4=1 7:5=1 .");
	send(k, { 1, 2, 0, 1, 1, 1, 1, 1, 1 }); expect("too many keys: nothing changes", shift + ".");
	send(k, { 1, 0, 0, 5, 0, 0, 0, 0, 0 }); expect("A and shift up", none + "7:4=0 7:5=1 .");
	send(k, { 2, 1 }); expect("a volume key is not for us", "");
	send(k, { 1, 0 }); expect("a cut-off report: only what is whole", none + ".");
	send(k, {}); send(k, { 9, 1, 2 }); expect("empty, unknown report", "");
	PIEBluetoothHIDDestroy(k);
	printf("%s let go of all keys at the end\n", got.find("7:5=0 ") != std::string::npos && got.back() == '.' ? "ok  " : (failed++, "FAIL")); got.clear();

	// A mouse: 5 buttons, 12-bit movement, a wheel; no report numbers.
	const Bytes mouse = { 0x05,1,0x09,2,0xa1,1,0x09,1,0xa1,0,0x05,9,0x19,1,0x29,5,0x15,0,0x25,1,0x95,5,0x75,1,0x81,2,0x95,1,0x75,3,0x81,1,
	    0x05,1,0x09,0x30,0x09,0x31,0x16,1,0xf8,0x26,0xff,7,0x75,12,0x95,2,0x81,6,0x09,0x38,0x15,0x81,0x25,0x7f,0x75,8,0x95,1,0x81,6,0xc0,0xc0 };
	auto *m = PIEBluetoothHIDCreate(mouse.data(), uint32_t(mouse.size()));
	send(m, { 1, 0xff, 0x2f, 0, 0xff }); expect("left button, 1 to the left, 2 down, wheel back", "9:1=1 9:2=0 9:3=0 9:4=0 9:5=0 1:30=-1 1:31=2 1:38=-1 .");
	PIEBluetoothHIDDestroy(m); got.clear();

	const Bytes gamepad = { 0x05,1,0x09,5,0xa1,1,0x15,0,0x26,0xff,0,0x09,0x30,0x09,0x31,0x75,8,0x95,2,0x81,2,0xc0 };
	printf("%s a stick with absolute axes is refused\n", PIEBluetoothHIDCreate(gamepad.data(), uint32_t(gamepad.size())) ? (failed++, "FAIL") : "ok  ");

	// Nonsense must do no harm (the sanitizers watch).
	uint32_t seed = 1, made = 0;
	auto next = [&] { seed = seed * 1664525 + 1013904223; return uint8_t(seed >> 24); };
	for (int i = 0; i < 200000; i++) {
		Bytes d = i & 1 ? keyboard : mouse;
		for (int j = 0; j < 6; j++) { d[next() % d.size()] = next(); }
		d.resize(1 + next() % d.size());
		if (auto *h = PIEBluetoothHIDCreate(d.data(), uint32_t(d.size()))) {
			made++;
			Bytes r(next() % 40); for (auto &b : r) { b = next(); }
			send(h, r); PIEBluetoothHIDDestroy(h);
		}
		got.clear();
	}
	printf("ok   200000 damaged descriptors, %u of them usable\n", made);
	printf("%s\n", failed ? "FAILED" : "all passed");
	return failed != 0;
}
