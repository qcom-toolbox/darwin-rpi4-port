// SPDX-License-Identifier: BSD-2-Clause
// How good is the sound that userland/audio/dsp.h makes? A sine goes in; its strength, the noise below 20 kHz and the
// response at several pitches are measured in what comes out.   cc -O2 dsp_test.c -lm && ./a.out
#include <stdio.h>
#include <stdlib.h>
#include "../../userland/audio/dsp.h"
enum { N = 48000, OUT = 4 * N };
static float in[2 * 2 * N]; static uint32_t out[2 * 2 * OUT]; static double y[OUT];
static int bad;

static double amplitude(double hz)
{
	double a = 0, b = 0;
	for (int i = 0; i < OUT; i++) { a += y[i] * cos(2 * M_PI * hz * i / OUT); b += y[i] * sin(2 * M_PI * hz * i / OUT); }
	return 2 * sqrt(a * a + b * b) / OUT;
}
static void run(double hz, double level, int pieces)
{
	static struct dsp d; dsp_init(&d, 651, 325);
	for (int i = 0; i < 2 * N; i++) { in[2 * i] = (float)(level * sin(2 * M_PI * hz * i / N)); in[2 * i + 1] = -in[2 * i]; }
	for (int i = 0; i < 2 * N; i += pieces) { int n = 2 * N - i < pieces ? 2 * N - i : pieces; dsp_run(&d, in + 2 * i, n, 1, 1, out + 8 * i); }
	for (int i = 0; i < OUT; i++) { y[i] = (out[2 * (OUT + i)] - 325.0) / 316.0; }
}
static void expect(const char *what, double value, double least, double most)
{
	int ok = value >= least && value <= most; bad |= !ok; printf("%-34s %9.2f   %s\n", what, value, ok ? "ok" : "WRONG");
}
// Everything between 20 Hz and 20 kHz except the tone, against the tone, in dB (a sum over every 1 Hz line of a subset)
static double clean(double hz)
{
	double tone = amplitude(hz), sum = 0; int lines = 0;
	for (int f = 21; f < 20000; f += 37) { if (fabs(f - hz) > 3) { double a = amplitude(f); sum += a * a; lines++; } }
	return 10 * log10(tone * tone / (sum / lines * 19980));
}
int main(void)
{
	run(1000, 0.9, 512); expect("1 kHz, level", amplitude(1000), 0.895, 0.905); expect("1 kHz, signal to noise, dB", clean(1000), 80, 200);
	for (int h = 2; h < 6; h++) { char s[40]; snprintf(s, sizeof(s), "harmonic %d, dB", h); expect(s, 20 * log10(amplitude(1000.0 * h) / 0.9 + 1e-12), -300, -85); }
	uint32_t low = ~0u, high = 0; for (int i = 0; i < 2 * OUT; i++) { low = out[i] < low ? out[i] : low; high = out[i] > high ? out[i] : high; }
	expect("lowest pulse", low, 0, 60); expect("highest pulse", high, 590, 651);
	static uint32_t once[sizeof(out) / 4]; memcpy(once, out, sizeof(out)); run(1000, 0.9, 137); expect("same in pieces of 137", memcmp(once, out, sizeof(out)), 0, 0);
	const int at[] = {50, 5000, 10000, 15000, 18000}; for (int i = 0; i < 5; i++) { char s[40]; run(at[i], 0.5, 512); snprintf(s, sizeof(s), "response at %d Hz, dB", at[i]); expect(s, 20 * log10(amplitude(at[i]) / 0.5), -1.0, 0.3); }
	run(15000, 0.5, 512); expect("mirror at 33 kHz, dB", 20 * log10(amplitude(33000) / 0.5 + 1e-12), -300, -50);
	run(1000, 1.0, 512); expect("full level", amplitude(1000), 0.99, 1.01); expect("full level, signal to noise, dB", clean(1000), 75, 200);
	run(0, 0, 512); double dc = 0; for (int i = 0; i < OUT; i++) { dc += y[i]; } expect("silence, offset in pulses", dc / OUT * 316, -0.05, 0.05);
	in[0] = NAN; in[1] = INFINITY; static struct dsp d; dsp_init(&d, 651, 325); dsp_run(&d, in, 512, 1, 1, out); high = 0; for (int i = 0; i < 4096; i++) { high = out[i] > high ? out[i] : high; } expect("not a number, infinity", high, 325, 651);
	puts(bad ? "FAIL" : "PASS"); return bad;
}
