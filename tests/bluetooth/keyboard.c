// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2027 The darwin-rpi4-port authors
//
// Stands in for bluetoothd and a Bluetooth keyboard with a pointing stick: announces it to the kernel's "IOBluetoothHCIController"
// (kexts/PIEBluetooth/PIEBluetoothHCI.cpp) and sends its reports there. For tests, as root; build/bluetooth.sh makes it
// (out/bluetooth/test-keyboard), nothing installs it.
//   test-keyboard type TEXT        a...z, 1...0, space, return as /
//   test-keyboard move DX DY [N]   moves the pointer N times, clicks once at the end
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const uint8_t descriptor[] = {
	0x05,1,0x09,6,0xa1,1,0x85,1,0x05,7,0x19,0xe0,0x29,0xe7,0x15,0,0x25,1,0x75,1,0x95,8,0x81,2,0x95,1,0x75,8,0x81,1,
	0x95,6,0x75,8,0x15,0,0x26,0xff,0,0x19,0,0x2a,0xff,0,0x81,0,0xc0,
	0x05,1,0x09,2,0xa1,1,0x85,2,0x09,1,0xa1,0,0x05,9,0x19,1,0x29,3,0x15,0,0x25,1,0x95,3,0x75,1,0x81,2,0x95,1,0x75,5,0x81,1,
	0x05,1,0x09,0x30,0x09,0x31,0x09,0x38,0x15,0x81,0x25,0x7f,0x75,8,0x95,3,0x81,6,0xc0,0xc0,
};
static io_connect_t driver;
static uint8_t *ring;
static const uint16_t connection = 0x40;

static void
order(uint32_t number)
{
	struct { uint64_t address[7], size[7]; uint32_t number; } __attribute__((packed)) o = { .number = number };
	uint8_t address[6] = { 0 }, about[287] = { 0 }; uint16_t packet = 1021; uint64_t length = sizeof(descriptor);
	strcpy((char *)about + 32, "Test keyboard");
	const void *p[6] = { &connection, address, &packet, about, descriptor, &length }; const size_t s[6] = { 2, 6, 2, sizeof(about), sizeof(descriptor), 8 };
	for (int i = 0; i < (number == 5 ? 6 : 1); i++) { o.address[i] = (uintptr_t)p[i]; o.size[i] = s[i]; }
	uint32_t result = 1; size_t n = sizeof(result);
	kern_return_t r = IOConnectCallStructMethod(driver, 0, &o, sizeof(o), &result, &n);
	printf("order %u: %#x, result %#x\n", number, r, result);
	if (r || result) { exit(1); }
}

static void
send(const uint8_t *report, uint16_t n)
{
	uint8_t m[32] = { connection & 0xff, 0x20 | connection >> 8, (uint8_t)(n + 5), 0, (uint8_t)(n + 1), 0, 0x13, 0, 0xa1 };
	volatile uint32_t *place = (volatile uint32_t *)ring;   // [0] read next, [1] write next
	memcpy(m + 9, report, n);
	uint32_t at = place[1];
	for (int i = 0; i < n + 9; i++) { ring[8 + at] = m[i]; at = at == 4096 ? 0 : at + 1; }
	__sync_synchronize(); place[1] = at;
	IOConnectTrap0(driver, 7);
	if (place[0] != place[1]) { fprintf(stderr, "the kernel did not take the report\n"); exit(1); }
	usleep(30000);
}

int
main(int argc, char **argv)
{
	mach_vm_address_t a = 0; mach_vm_size_t size = 0;
	if (argc < 3) { fprintf(stderr, "usage: test-keyboard type TEXT | move DX DY [N]\n"); return 2; }
	io_service_t s = IOServiceGetMatchingService(MACH_PORT_NULL, IOServiceNameMatching("IOBluetoothHCIController"));
	kern_return_t r = s ? IOServiceOpen(s, mach_task_self(), 0, &driver) : kIOReturnNoDevice;
	if (!r) { r = IOConnectMapMemory64(driver, 0xff, mach_task_self(), &a, &size, kIOMapAnywhere); }
	if (r) { fprintf(stderr, "no Bluetooth controller: %#x\n", r); return 1; }
	ring = (uint8_t *)(uintptr_t)a; order(5);
	if (!strcmp(argv[1], "type")) {
		for (const char *c = argv[2]; *c; c++) {
			uint8_t key = *c >= 'a' && *c <= 'z' ? 4 + *c - 'a' : *c >= '1' && *c <= '9' ? 30 + *c - '1' : *c == '0' ? 39 : *c == ' ' ? 44 : *c == '/' ? 40 : 0;
			if (key) { send((uint8_t[9]){ 1, 0, 0, key }, 9); send((uint8_t[9]){ 1 }, 9); }
		}
	} else {
		for (int i = argc > 4 ? atoi(argv[4]) : 1; i > 0; i--) { send((uint8_t[5]){ 2, 0, (uint8_t)atoi(argv[2]), argc > 3 ? (uint8_t)atoi(argv[3]) : 0, 0 }, 5); }
		send((uint8_t[5]){ 2, 1 }, 5); send((uint8_t[5]){ 2 }, 5);
	}
	order(6); IOServiceClose(driver);
	return 0;
}
