// SPDX-License-Identifier: BSD-2-Clause
// From floating point at 48 kHz to pulse lengths at 192 kHz. A pulse has only 652 lengths (56 dB). Four pulses for each frame
// and the error of each pulse taken into account in the next three move that noise above what can be heard.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

enum { DSP_OVER = 4, DSP_TAPS = 24, DSP_CHANNELS = 2 };
struct dsp {
	float taps[DSP_OVER][DSP_TAPS];                 // the filter between the frames, one row for each of the four pulses
	float last[DSP_CHANNELS][2 * DSP_TAPS];         // the last frames, twice, so that they are always in one piece
	float error[DSP_CHANNELS][3];
	unsigned at;
	uint32_t noise;
	float middle;
	int range;
};

static void dsp_reset(struct dsp *d)
{
	memset(d->last, 0, sizeof(d->last)); memset(d->error, 0, sizeof(d->error)); d->at = 0;
}

static void dsp_init(struct dsp *d, int range, int silence)
{
	const int n = DSP_OVER * DSP_TAPS; const double cut = 0.5 / DSP_OVER * 0.94; double h[DSP_OVER * DSP_TAPS];
	for (int i = 0; i < n; i++) {                   // a low pass at 22.5 kHz with Blackman's window
		double x = i - (n - 1) / 2.0, w = 0.42 - 0.5 * cos(2 * M_PI * (i + 0.5) / n) + 0.08 * cos(4 * M_PI * (i + 0.5) / n);
		h[i] = (fabs(x) < 1e-9 ? 2 * cut : sin(2 * M_PI * cut * x) / (M_PI * x)) * w;
	}
	for (int p = 0; p < DSP_OVER; p++) {
		double sum = 0;
		for (int t = 0; t < DSP_TAPS; t++) { sum += h[t * DSP_OVER + p]; }
		for (int t = 0; t < DSP_TAPS; t++) { d->taps[p][DSP_TAPS - 1 - t] = (float)(h[t * DSP_OVER + p] / sum); }
	}
	d->middle = (float)silence; d->range = range; d->noise = 1; dsp_reset(d);
}

// frames of two channels in, 4 * frames of two channels out; gain is 0...1
static void dsp_run(struct dsp *d, const float *in, unsigned frames, float from, float to, uint32_t *out)
{
	// The noise is filtered by (1 - z)(1 - 2 cos(w) z + z^2), z one pulse back: none at 0 Hz and at 15.5 kHz, where it would be strongest.
	const float k = 1 + 2 * 0.87402f, full = d->middle - 9, step = frames ? (to - from) / frames : 0;      // 9: room for the noise
	for (unsigned f = 0; f < frames; f++) {
		const float gain = (from + step * f) * full;
		for (int c = 0; c < DSP_CHANNELS; c++) {
			float x = in[DSP_CHANNELS * f + c];
			x = x > 1 ? 1 : x >= -1 ? x : x < -1 ? -1 : 0;          // the last: not a number
			d->last[c][d->at] = d->last[c][d->at + DSP_TAPS] = x * gain;
		}
		d->at = d->at + 1 == DSP_TAPS ? 0 : d->at + 1;
		for (int p = 0; p < DSP_OVER; p++) {
			for (int c = 0; c < DSP_CHANNELS; c++) {
				const float *x = &d->last[c][d->at], *h = d->taps[p];
				float s = 0, *e = d->error[c];
				for (int t = 0; t < DSP_TAPS; t++) { s += x[t] * h[t]; }
				d->noise = d->noise * 1664525 + 1013904223;
				const float want = d->middle + s - k * e[0] + k * e[1] - e[2];
				int v = (int)floorf(want + 0.5f + ((int32_t)d->noise * (0.5f / 2147483648.0f)));
				v = v < 0 ? 0 : v > d->range ? d->range : v;
				float off = v - want; off = off > 2 ? 2 : off < -2 ? -2 : off;
				e[2] = e[1]; e[1] = e[0]; e[0] = off;
				*out++ = (uint32_t)v;
			}
		}
	}
}
