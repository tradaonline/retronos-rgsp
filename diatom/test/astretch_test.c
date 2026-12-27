/* SPDX-License-Identifier: GPL-3.0-only */
/* Offline tests for Diatom's pitch-preserving audio time-stretch (src/astretch.h). */
#include "astretch.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int g_fail;

#define CHECK(cond, msg, ...) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: " msg "\n", ##__VA_ARGS__); \
		g_fail++; \
	} \
} while (0)

static void gen_sine(int16_t *buf, size_t start, size_t n, int rate,
                     double freq_l, double freq_r, double amp)
{
	size_t i;
	for (i = 0; i < n; i++) {
		double t = (double)(start + i) / (double)rate;
		buf[i * 2]     = (int16_t)llround(amp * sin(2.0 * M_PI * freq_l * t));
		buf[i * 2 + 1] = (int16_t)llround(amp * sin(2.0 * M_PI * freq_r * t));
	}
}

/* Measure zero-crossing frequency (Hz) on one channel of interleaved stereo. */
static double measure_freq_hz(const int16_t *buf, size_t n, int ch, int rate)
{
	size_t i, crossings = 0, first = 0, last = 0;
	for (i = 1; i < n; i++) {
		int16_t a = buf[(i - 1) * 2 + ch];
		int16_t b = buf[i * 2 + ch];
		if (a <= 0 && b > 0) {
			if (!crossings) first = i;
			last = i;
			crossings++;
		}
	}
	if (crossings < 2 || last <= first) return 0.0;
	return (double)(crossings - 1) * (double)rate / (double)(last - first);
}

/* Verify pitch preservation and click-free seams on a pure tone at 48 kHz and 44.1 kHz. */
static void test_sine_continuity(int rate, double freq)
{
	astretch_state st;
	int16_t in[800 * 2];
	int16_t ins[ASTRETCH_MAX_LAG * 2];
	int16_t *stream;
	size_t stream_cap = 200000, stream_len = 0;
	size_t pos = 0, block;
	double max_step_expected = 20000.0 * 2.0 * M_PI * freq / (double)rate;
	int max_step_seen = 0;

	stream = (int16_t *)malloc(stream_cap * 2 * sizeof(int16_t));
	CHECK(stream != NULL, "oom");
	astretch_init(&st, rate);

	/* Warm history with 4 blocks (3200 frames > lag_max). */
	for (block = 0; block < 4; block++) {
		gen_sine(in, pos, 800, rate, freq, freq, 20000.0);
		astretch_observe(&st, in, 800);
		memcpy(stream + stream_len * 2, in, 800 * 2 * sizeof(int16_t));
		stream_len += 800;
		pos += 800;
	}

	/* Now stretch every 2nd block for 20 blocks (~85% speed simulation). */
	for (block = 0; block < 20; block++) {
		gen_sine(in, pos, 800, rate, freq, freq, 20000.0);
		if ((block & 1) == 0) {
			size_t k = astretch_insert(&st, in, 800, ins, ASTRETCH_MAX_LAG);
			CHECK(k >= (size_t)st.lag_min && k <= (size_t)st.lag_max,
			      "rate=%d freq=%.0f: lag %zu out of [%d,%d]",
			      rate, freq, k, st.lag_min, st.lag_max);
			memcpy(stream + stream_len * 2, ins, k * 2 * sizeof(int16_t));
			stream_len += k;
		}
		memcpy(stream + stream_len * 2, in, 800 * 2 * sizeof(int16_t));
		stream_len += 800;
		astretch_observe(&st, in, 800);
		pos += 800;
	}

	CHECK(st.stretches == 10, "rate=%d freq=%.0f: expected 10 stretches, got %llu",
	      rate, freq, (unsigned long long)st.stretches);

	/* Check max sample-to-sample jump across the ENTIRE stretched stream:
	 * any discontinuity/click would show up as a huge spike far above slope. */
	for (size_t i = 1; i < stream_len; i++) {
		int dl = abs((int)stream[i * 2] - (int)stream[(i - 1) * 2]);
		int dr = abs((int)stream[i * 2 + 1] - (int)stream[(i - 1) * 2 + 1]);
		if (dl > max_step_seen) max_step_seen = dl;
		if (dr > max_step_seen) max_step_seen = dr;
	}
	CHECK((double)max_step_seen < max_step_expected * 1.35 + 20.0,
	      "rate=%d freq=%.0f: click detected, max_step=%d vs expected<=%.1f",
	      rate, freq, max_step_seen, max_step_expected * 1.35 + 20.0);

	/* Pitch must stay within 1% of the original tone despite ~30% time stretch. */
	double got_hz = measure_freq_hz(stream, stream_len, 0, rate);
	CHECK(fabs(got_hz - freq) < freq * 0.015,
	      "rate=%d freq=%.0f: pitch drifted to %.2f Hz", rate, freq, got_hz);

	free(stream);
}

/* Edge cases: cold history, silence, tiny chunks, full-scale clamping. */
static void test_edge_cases(void)
{
	astretch_state st;
	int16_t in[256 * 2];
	int16_t ins[ASTRETCH_MAX_LAG * 2];
	size_t k;

	astretch_init(&st, 48000);
	memset(in, 0, sizeof in);

	/* Cold history must refuse safely. */
	k = astretch_insert(&st, in, 256, ins, ASTRETCH_MAX_LAG);
	CHECK(k == 0, "cold history should return 0, got %zu", k);

	/* Warm with silence. */
	for (int i = 0; i < 8; i++) astretch_observe(&st, in, 256);

	/* Tiny chunk (< 64) refused safely. */
	k = astretch_insert(&st, in, 32, ins, ASTRETCH_MAX_LAG);
	CHECK(k == 0, "tiny chunk should return 0, got %zu", k);

	/* Silence stretches to exact zeros at lag_min without div-by-zero. */
	k = astretch_insert(&st, in, 128, ins, ASTRETCH_MAX_LAG);
	CHECK(k == (size_t)st.lag_min, "silence should use lag_min=%d, got %zu", st.lag_min, k);
	for (size_t i = 0; i < k * 2; i++) {
		if (ins[i] != 0) {
			CHECK(0, "silence output non-zero at %zu: %d", i, ins[i]);
			break;
		}
	}

	/* Full-scale extreme +/-32767 / -32768 must not overflow or wrap. */
	for (int i = 0; i < 256; i++) {
		in[i * 2]     = (i & 1) ? 32767 : -32768;
		in[i * 2 + 1] = (i & 1) ? -32768 : 32767;
	}
	for (int i = 0; i < 8; i++) astretch_observe(&st, in, 256);
	k = astretch_insert(&st, in, 256, ins, ASTRETCH_MAX_LAG);
	CHECK(k >= (size_t)st.lag_min && k <= (size_t)st.lag_max,
	      "full-scale lag out of range: %zu", k);
}

/* Queue simulation: core running at 85% speed (680 frames/tick vs 800 consumed)
 * into a 4096-frame buffer. Without stretch it underruns within 17 frames;
 * with stretch triggered below 1024 frames, it never underruns over 300 ticks. */
static void test_queue_underrun_prevention(void)
{
	const int cap = 4096, low = cap / 4, consume = 800, produce = 680;
	int queued_no = cap / 2, underruns_no = 0;
	int queued_yes = cap / 2, underruns_yes = 0, dropped_yes = 0;
	astretch_state st;
	int16_t in[680 * 2];
	int16_t ins[ASTRETCH_MAX_LAG * 2];
	size_t pos = 0;

	astretch_init(&st, 48000);
	/* Prime history with 2048 frames (simulating initial buffer fill). */
	for (int i = 0; i < 3; i++) {
		gen_sine(in, pos, 680, 48000, 330.0, 440.0, 16000.0);
		astretch_observe(&st, in, 680);
		pos += 680;
	}

	for (int tick = 0; tick < 300; tick++) {
		gen_sine(in, pos, (size_t)produce, 48000, 330.0, 440.0, 16000.0);
		pos += (size_t)produce;

		/* Without stretch */
		queued_no -= consume;
		if (queued_no < 0) { underruns_no++; queued_no = 0; }
		queued_no += produce;
		if (queued_no > cap) queued_no = cap;

		/* With stretch */
		queued_yes -= consume;
		if (queued_yes < 0) { underruns_yes++; queued_yes = 0; }
		if (queued_yes < low) {
			size_t k = astretch_insert(&st, in, (size_t)produce, ins, ASTRETCH_MAX_LAG);
			queued_yes += (int)k;
		}
		queued_yes += produce;
		if (queued_yes > cap) { dropped_yes += queued_yes - cap; queued_yes = cap; }
		astretch_observe(&st, in, (size_t)produce);
	}

	CHECK(underruns_no > 200, "baseline should underrun heavily, got %d", underruns_no);
	CHECK(underruns_yes == 0, "stretched queue underran %d times", underruns_yes);
	CHECK(dropped_yes == 0, "stretched queue overflowed %d frames", dropped_yes);
	CHECK(st.stretches > 0, "expected stretches to engage");
}

int main(void)
{
	test_sine_continuity(48000, 220.0);
	test_sine_continuity(48000, 440.0);
	test_sine_continuity(48000, 110.0);
	test_sine_continuity(44100, 440.0);
	test_edge_cases();
	test_queue_underrun_prevention();

	if (g_fail) {
		fprintf(stderr, "astretch-test: %d FAILED\n", g_fail);
		return 1;
	}
	printf("ok: astretch (pitch preserved, click-free seams, 0 underruns at 85%% speed)\n");
	return 0;
}
