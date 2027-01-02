// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2027 The darwin-rpi4-port authors
//
// The Pi 4's Bluetooth chip before XNU's own service takes it: reset, its maker's patch file (when there is one), its address.
//   pie-bluetooth start       all of that, then tells the driver that the chip is ready; bluetoothd finds it from then on
//   pie-bluetooth info        what the chip says about itself (only while bluetoothd does not have it)
//   pie-bluetooth scan [S]    Bluetooth Low Energy devices that are heard within S seconds (default 5), likewise
// Commands: Bluetooth core specification, volume 4, part E. The maker's own ones (group 0x3f): Cypress/Infineon's published
// "HCI download" description: 0x2e prepares the download, each record of a .hcd file is a command, the last one starts it.
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if_dl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <termios.h>
#include <unistd.h>

static const char *const kPatch = "/usr/share/firmware/brcm/BCM4345C0.hcd";
static int port = -1;

static double now(void) { struct timeval t; gettimeofday(&t, NULL); return t.tv_sec + t.tv_usec / 1e6; }

static int set_speed(unsigned baud)
{
	struct termios t;
	if (tcgetattr(port, &t)) { return -1; }
	cfmakeraw(&t); t.c_cflag |= CLOCAL | CREAD | CRTSCTS; t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
	cfsetspeed(&t, baud);
	return tcsetattr(port, TCSADRAIN, &t);
}

static int take(uint8_t *to, size_t n, double until)
{
	for (size_t got = 0; got < n;) {
		double left = until - now();
		if (left <= 0) { return -1; }
		fd_set f; FD_ZERO(&f); FD_SET(port, &f);
		struct timeval t = {(time_t)left, (suseconds_t)((left - (time_t)left) * 1e6)};
		if (select(port + 1, &f, NULL, NULL, &t) <= 0) { continue; }
		ssize_t r = read(port, to + got, n - got);
		if (r < 0 && errno != EAGAIN && errno != EINTR) { return -1; }
		if (r > 0) { got += (size_t)r; }
	}
	return 0;
}

// The next event: code in e[0], length in e[1], then the body. 0, or -1 after the time.
static int next_event(uint8_t e[257], double until)
{
	for (;;) {
		uint8_t kind;
		if (take(&kind, 1, until)) { return -1; }
		if (kind != 4) { continue; }
		return take(e, 2, until) || take(e + 2, e[1], until) ? -1 : 0;
	}
}

// Sends a command and waits for its answer. The result: length of the answer after its status byte, or -1.
static int command(unsigned op, const void *body, unsigned n, uint8_t *answer, double seconds)
{
	uint8_t out[260] = {1, op & 255, (uint8_t)(op >> 8), (uint8_t)n}, e[257];
	memcpy(out + 4, body, n);
	for (unsigned sent = 0; sent < n + 4;) {
		ssize_t w = write(port, out + sent, n + 4 - sent);
		if (w < 0 && errno != EAGAIN && errno != EINTR) { perror("pie-bluetooth: write"); return -1; }
		if (w > 0) { sent += (unsigned)w; } else { usleep(2000); }
	}
	for (double until = now() + seconds; !next_event(e, until);) {
		if (e[0] == 0x0e && e[1] >= 4 && (e[3] | e[4] << 8) == (int)op) {
			if (e[5]) { fprintf(stderr, "pie-bluetooth: command %04x: error %02x\n", op, e[5]); return -1; }
			if (answer) { memcpy(answer, e + 6, e[1] - 4); }
			return e[1] - 4;
		}
	}
	return -1;
}

static int reset(void)
{
	for (int i = 0; i < 4; i++) {
		tcflush(port, TCIOFLUSH);
		if (command(0x0c03, "", 0, NULL, 1) >= 0) { return 0; }
	}
	fprintf(stderr, "pie-bluetooth: the chip does not answer\n");
	return -1;
}

static io_service_t driver(void) { return IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("PIEBluetooth")); }

static kern_return_t tell(const char *what)
{
	io_service_t s = driver();
	if (!s) { return kIOReturnNoDevice; }
	CFStringRef k = CFStringCreateWithCString(NULL, what, kCFStringEncodingUTF8);
	kern_return_t r = IORegistryEntrySetCFProperty(s, k, kCFBooleanTrue);
	CFRelease(k); IOObjectRelease(s);
	return r;
}

static int patch(void)
{
	FILE *f = fopen(kPatch, "rb");
	if (!f) { printf("no patch file: the chip runs with what it has built in\n"); return 0; }
	if (command(0xfc2e, "", 0, NULL, 2) < 0) { fclose(f); return -1; }
	usleep(50000);
	uint8_t head[3], body[255]; unsigned records = 0;
	while (fread(head, 1, 3, f) == 3) {
		if (fread(body, 1, head[2], f) != head[2]) { fprintf(stderr, "pie-bluetooth: the patch file is cut off\n"); fclose(f); return -1; }
		if (command(head[0] | head[1] << 8, body, head[2], NULL, 2) < 0) {
			fprintf(stderr, "pie-bluetooth: record %u of the patch file was not accepted\n", records); fclose(f); return -1;
		}
		records++;
	}
	fclose(f); usleep(300000);
	printf("patch file: %u records\n", records);
	return reset();
}

// The Pi's addresses follow each other: Ethernet, Wi-Fi, Bluetooth. Our own port is always en0.
static int address(uint8_t to[6])
{
	struct ifaddrs *all, *i; int found = -1;
	if (getifaddrs(&all)) { return -1; }
	for (i = all; i; i = i->ifa_next) {
		const struct sockaddr_dl *d = (const void *)i->ifa_addr;
		if (!d || d->sdl_family != AF_LINK || strcmp(i->ifa_name, "en0") || d->sdl_alen != 6) { continue; }
		memcpy(to, LLADDR(d), 6); found = 0;
	}
	freeifaddrs(all);
	if (!found) { unsigned low = (to[3] << 16 | to[4] << 8 | to[5]) + 2; to[3] = low >> 16; to[4] = low >> 8; to[5] = low; }
	return found;
}

static int info(void)
{
	uint8_t a[256];
	if (command(0x1001, "", 0, a, 2) < 8) { return -1; }
	printf("version %u (revision %04x), maker %u, build %04x\n", a[0], a[1] | a[2] << 8, a[4] | a[5] << 8, a[6] | a[7] << 8);
	if (command(0xfc79, "", 0, a, 2) > 0) { printf("the maker's number of the chip: %u\n", a[0]); }
	int n = command(0x0c14, "", 0, a, 2);
	if (n > 0) { a[n < 255 ? n : 255] = 0; printf("name \"%s\"\n", a); }
	return 0;
}

static int scan(double seconds)
{
	const uint8_t how[7] = {1, 0x60, 0, 0x60, 0, 0, 0}, on[2] = {1, 1}, off[2] = {0, 0}; uint8_t e[257]; unsigned found = 0;
	const uint8_t events[8] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x3f};
	if (command(0x0c01, events, 8, NULL, 2) < 0 || command(0x200b, how, 7, NULL, 2) < 0 || command(0x200c, on, 2, NULL, 2) < 0) { return -1; }
	for (double until = now() + seconds; !next_event(e, until);) {
		if (e[0] != 0x3e || e[2] != 2 || e[1] < 12) { continue; }
		const uint8_t *r = e + 4; char name[64] = ""; unsigned n = r[8];
		for (unsigned k = 0; k + 1 < n && r[9 + k]; k += r[9 + k] + 1u) {
			unsigned l = r[9 + k] - 1u;
			if ((r[10 + k] == 8 || r[10 + k] == 9) && l < sizeof(name) && k + 1 + l < n + 1) { memcpy(name, r + 11 + k, l); name[l] = 0; }
		}
		found++;
		if (r[0] == 4 || name[0]) { printf("  %02x:..:%02x  %4d dBm  %s\n", r[7], r[2], (int8_t)r[9 + n], name); }
	}
	command(0x200c, off, 2, NULL, 2);
	printf("%u devices\n", found);
	return 0;
}

int main(int c, char **v)
{
	const char *what = c > 1 ? v[1] : "";
	const int start = !strcmp(what, "start");
	if (!start && strcmp(what, "info") && strcmp(what, "scan")) { fprintf(stderr, "usage: pie-bluetooth start | info | scan [SECONDS]\n"); return 2; }
	setvbuf(stdout, NULL, _IOLBF, 0);
	for (int i = 0; i < 20 && !driver(); i++) { usleep(250000); }
	if (start && tell("Reset")) { fprintf(stderr, "pie-bluetooth: no driver, or not the administrator\n"); return 1; }
	static const char *const names[] = {"/dev/cu.pie-bluetooth", "/dev/cu.BLTH"};           // before and after "start"
	for (int i = 0; i < 40 && (port = open(names[start ? 0 : i % 2], O_RDWR | O_NOCTTY | O_NONBLOCK)) < 0; i++) { usleep(125000); }
	if (port < 0) { perror("pie-bluetooth: the chip's port"); return 1; }
	if (set_speed(115200)) { perror("pie-bluetooth: 115200 baud"); return 1; }
	int bad = reset();
	if (!bad && start) {
		uint8_t a[6], turned[6];
		bad = patch();
		int none = bad;
		for (int i = 0; !bad && i < 60 && (none = address(a)); i++) { usleep(500000); }     // early in the boot it may not be there yet
		if (none) {
			if (!bad) { printf("no Ethernet port: the chip keeps its own address\n"); }
		} else {
			for (int i = 0; i < 6; i++) { turned[i] = a[5 - i]; }
			if (command(0xfc01, turned, 6, NULL, 2) < 0) { fprintf(stderr, "pie-bluetooth: the address was not accepted\n"); }
		}
	}
	if (!bad) { bad = info(); }
	if (!bad && !strcmp(what, "scan")) { bad = scan(c > 2 ? atof(v[2]) : 5); }
	close(port);
	if (bad || !start) { return bad ? 1 : 0; }
	kern_return_t r = tell("Ready");
	printf(r ? "not announced: 0x%x\n" : "the chip is ready\n", r);
	return r != 0;
}
