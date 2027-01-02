// SPDX-License-Identifier: BSD-2-Clause
// Plays a tone straight through the sound driver, without coreaudiod, and checks the driver's clock against the hardware.
//   pie-beep [SECONDS [HERTZ [LEVEL]]]       default 2 s of 440 Hz at 0.1 of full level; 0 seconds: only the check
//   pie-beep listen SECONDS                  tells what other programs play
#include <IOKit/IOKitLib.h>
#include <mach/mach_time.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../../kexts/PIEAudio/PIEAudio.h"
#include "dsp.h"

// What is played by whoever plays: level and pitch of each half second, read from the ring a little behind the hardware.
static int listen_to(io_connect_t c, const struct PIEAudioInfo *i, const uint32_t *ring, double seconds, double rate)
{
	const uint32_t periods = (uint32_t)(i->ringBytes / 8); uint32_t at = 0; uint64_t p[2], begin = mach_absolute_time(); uint32_t n = 2; double sum = 0, slow = 0, peak = 0; int cross = 0, count = 0, loud = 0; bool high = false;
	if (IOConnectCallScalarMethod(c, kPIEAudioPosition, NULL, 0, p, &n)) { return 1; }
	mach_timebase_info_data_t base; mach_timebase_info(&base); at = (uint32_t)(p[0] / 8);
	while ((mach_absolute_time() - begin) * (double)base.numer / base.denom / 1e9 < seconds) {
		usleep(20000); n = 2; IOConnectCallScalarMethod(c, kPIEAudioPosition, NULL, 0, p, &n);
		for (uint32_t end = (uint32_t)(p[0] / 8); at != end; at = (at + 1) % periods) {
			double x = ((double)ring[2 * at] - i->silence) / i->silence; slow += (x - slow) * 0.05; sum += slow * slow; peak = fabs(slow) > peak ? fabs(slow) : peak;
			if (!high && slow > 0.003) { high = true; cross++; } else if (high && slow < -0.003) { high = false; }
			if (++count == (int)(rate * i->perFrame / 2)) { if (peak > 0.003) { printf("%5.1f s  level %.4f  highest %.3f  about %d Hz\n", (mach_absolute_time() - begin) * (double)base.numer / base.denom / 1e9, sqrt(sum / count), peak, cross * 2); loud++; } sum = peak = 0; cross = count = 0; }
		}
	}
	printf("listened %.0f s: %s\n", seconds, loud ? "there was sound" : "silence"); return 0;
}

int main(int argc, char **argv)
{
	const bool listen = argc > 2 && !strcmp(argv[1], "listen");
	double seconds = listen ? 0 : argc > 1 ? atof(argv[1]) : 2, hertz = argc > 2 ? atof(argv[2]) : 440, level = argc > 3 ? atof(argv[3]) : 0.1;
	io_service_t service = IOServiceGetMatchingService(0, IOServiceMatching("PIEAudio"));
	if (!service) { puts("no driver"); return 1; }
	io_connect_t c; kern_return_t r = IOServiceOpen(service, mach_task_self(), 0, &c);
	if (r) { printf("open: 0x%x\n", r); return 1; }
	struct PIEAudioInfo i; uint32_t n = kPIEAudioInfoCount; mach_vm_address_t at = 0; mach_vm_size_t size = 0; mach_timebase_info_data_t base;
	r = IOConnectCallScalarMethod(c, kPIEAudioInfo, NULL, 0, (uint64_t *)&i, &n);
	if (!r) { r = IOConnectMapMemory64(c, 0, mach_task_self(), &at, &size, kIOMapAnywhere); }
	if (r) { printf("driver: 0x%x\n", r); return 1; }
	mach_timebase_info(&base);
	const double tick = (double)base.numer / base.denom / 1e9, turn = (double)i.ticks / i.per; const uint32_t periods = (uint32_t)(i.ringBytes / 8);
	printf("ring %llu bytes, %llu lengths, %.2f Hz, one turn %.3f ms%s\n", (unsigned long long)i.ringBytes, (unsigned long long)i.range,
	    periods / i.perFrame / (turn * tick), turn * tick * 1e3, i.dry ? ", dry" : "");
	if (listen) { setvbuf(stdout, NULL, _IOLBF, 0); return listen_to(c, &i, (const uint32_t *)at, atof(argv[2]), periods / i.perFrame / (turn * tick)); }
	// Where the hardware reads, against where the calculation says it must be.
	double least = 1e9, most = -1e9;
	for (int k = 0; k < 40; k++) {
		uint64_t p[2]; n = 2;
		if ((r = IOConnectCallScalarMethod(c, kPIEAudioPosition, NULL, 0, p, &n))) { printf("position: 0x%x\n", r); return 1; }
		double must = (double)((uint64_t)((__uint128_t)(p[1] - i.start) * i.per * 1024 / i.ticks) % 1024) / 1024 * i.ringBytes, off = p[0] - must;
		off += off > i.ringBytes / 2.0 ? -(double)i.ringBytes : off < -(i.ringBytes / 2.0) ? (double)i.ringBytes : 0;
		off = off / i.ringBytes * turn * tick * 1e6; least = off < least ? off : least; most = off > most ? off : most;
		usleep(50000);
	}
	printf("hardware against calculation after %.0f s: %.0f...%.0f us (a step of the calculation is %.0f us)\n", (mach_absolute_time() - i.start) * tick, least, most, turn * tick * 1e6 / 1024);
	if (seconds <= 0) { return 0; }

	static struct dsp d; enum { PIECE = 480 }; static float in[PIECE * 2]; static uint32_t out[PIECE * 8];
	uint32_t *ring = (uint32_t *)at; const uint64_t on = 1, off = 0; const uint32_t frames = periods / (uint32_t)i.perFrame; double phase = 0;
	dsp_init(&d, (int)i.range, (int)i.silence);
	if ((r = IOConnectCallScalarMethod(c, kPIEAudioRun, &on, 1, NULL, NULL))) { printf("run: 0x%x\n", r); return 1; }
	const double rate = frames / (turn * tick); uint64_t frame = (uint64_t)((mach_absolute_time() - i.start) * tick * rate) + 2048, total = (uint64_t)(seconds * rate), done = 0, late = 0;
	while (done < total + 4800) {
		double now = (mach_absolute_time() - i.start) * tick * rate;
		if (frame > now + 4096) { usleep(5000); continue; }
		late += frame < now + 64;
		for (int k = 0; k < PIECE; k++, done++) {
			double edge = done < 960 ? done / 960.0 : done > total ? 0 : total - done < 960 ? (total - done) / 960.0 : 1;
			in[2 * k] = in[2 * k + 1] = (float)(level * edge * sin(phase)); phase += 2 * M_PI * hertz / rate;
		}
		dsp_run(&d, in, PIECE, 1, 1, out);
		for (int k = 0; k < PIECE * 4; k++) { uint32_t p = (uint32_t)((frame * 4 + k) % periods); ring[2 * p] = out[2 * k]; ring[2 * p + 1] = out[2 * k + 1]; }
		frame += PIECE;
	}
	usleep(100000);
	IOConnectCallScalarMethod(c, kPIEAudioRun, &off, 1, NULL, NULL);
	printf("played %.1f s of %.0f Hz, %llu pieces late\n", seconds, hertz, (unsigned long long)late);
	return 0;
}
