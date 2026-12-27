/* SPDX-License-Identifier: GPL-3.0-only */
#include "astretch.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Minimum input length accepted for crossfade matching (~1.3 ms at 48 kHz).
 * Smaller fragments pass through untouched and wait for the next block. */
#define MIN_FADE_FRAMES 64

/* Below this mean-square mono energy per sample (roughly -66 dBFS), treat the
 * passage as silent and skip the lag correlation search. */
#define SILENCE_ENERGY_PER_SAMPLE 64LL

void astretch_init(astretch_state *s, int rate)
{
	int i;

	memset(s, 0, sizeof *s);
	if (rate < 8000) rate = 8000;
	if (rate > ASTRETCH_MAX_RATE) rate = ASTRETCH_MAX_RATE;

	s->rate     = rate;
	s->lag_min  = (rate * 7) / 1000;
	s->lag_max  = (rate * 20) / 1000;
	s->fade_len = (rate * 4) / 1000;

	if (s->fade_len < MIN_FADE_FRAMES) s->fade_len = MIN_FADE_FRAMES;
	if (s->fade_len > ASTRETCH_MAX_FADE) s->fade_len = ASTRETCH_MAX_FADE;
	if (s->lag_min < s->fade_len) s->lag_min = s->fade_len;
	if (s->lag_max > ASTRETCH_MAX_LAG) s->lag_max = ASTRETCH_MAX_LAG;
	if (s->lag_max < s->lag_min) s->lag_max = s->lag_min;

	/* Raised-cosine (Hann half-window) strictly inside (0, 1) so j=0 starts
	 * cleanly on `in[0]` and j=fade_len-1 lands cleanly on `hist[E-L+fade-1]`. */
	for (i = 0; i < s->fade_len; i++) {
		double t = (double)(i + 1) / (double)(s->fade_len + 1);
		s->fade_w[i] = (float)(0.5 * (1.0 - cos(M_PI * t)));
	}
}

void astretch_observe(astretch_state *s, const int16_t *in, size_t frames)
{
	if (!s || !in || frames == 0) return;

	if (frames >= ASTRETCH_HIST_CAP) {
		const int16_t *tail = in + (frames - ASTRETCH_HIST_CAP) * 2;
		memcpy(s->hist, tail, ASTRETCH_HIST_CAP * 2 * sizeof(int16_t));
		s->hist_len = ASTRETCH_HIST_CAP;
		return;
	}
	if (s->hist_len + frames > ASTRETCH_HIST_CAP) {
		size_t drop = (s->hist_len + frames) - ASTRETCH_HIST_CAP;
		size_t keep = s->hist_len - drop;
		memmove(s->hist, s->hist + drop * 2, keep * 2 * sizeof(int16_t));
		s->hist_len = keep;
	}
	memcpy(s->hist + s->hist_len * 2, in, frames * 2 * sizeof(int16_t));
	s->hist_len += frames;
}

/* Normalized similarity 2*dot(a,b) / (||a||^2 + ||b||^2) in [-1, 1] on mono
 * downmixes of stereo int16 streams. Equals +1 iff both phase and amplitude
 * match identically; avoids sqrt in the search loop. */
static double match_score(const int16_t *a, const int16_t *b, int len, int stride)
{
	int64_t dot = 0, ea = 0, eb = 0;
	int i;

	for (i = 0; i < len; i += stride) {
		int64_t ma = ((int64_t)a[i * 2] + (int64_t)a[i * 2 + 1]) >> 1;
		int64_t mb = ((int64_t)b[i * 2] + (int64_t)b[i * 2 + 1]) >> 1;
		dot += ma * mb;
		ea  += ma * ma;
		eb  += mb * mb;
	}
	if (ea + eb == 0) return 1.0;
	return (2.0 * (double)dot) / (double)(ea + eb);
}

static int find_best_lag(const astretch_state *s, const int16_t *tmpl, int flen)
{
	const size_t E = s->hist_len;
	int64_t ea = 0;
	int i, lag, coarse_best = s->lag_min, best_lag;
	double best_score = -2.0;

	/* Fast silence check: avoid pointless correlation when audio is quiet. */
	for (i = 0; i < flen; i += 2) {
		int64_t m = ((int64_t)tmpl[i * 2] + (int64_t)tmpl[i * 2 + 1]) >> 1;
		ea += m * m;
	}
	if (ea < SILENCE_ENERGY_PER_SAMPLE * (int64_t)((flen + 1) / 2))
		return s->lag_min;

	/* Coarse pass: lag step 4, sample stride 2. */
	for (lag = s->lag_min; lag <= s->lag_max; lag += 4) {
		const int16_t *cand = s->hist + (E - (size_t)lag) * 2;
		double sc = match_score(tmpl, cand, flen, 2);
		if (sc > best_score) {
			best_score = sc;
			coarse_best = lag;
		}
	}

	/* Fine pass: sample-accurate refinement around coarse winner. */
	best_lag = coarse_best;
	best_score = -2.0;
	{
		int lo = coarse_best - 3;
		int hi = coarse_best + 3;
		if (lo < s->lag_min) lo = s->lag_min;
		if (hi > s->lag_max) hi = s->lag_max;
		for (lag = lo; lag <= hi; lag++) {
			const int16_t *cand = s->hist + (E - (size_t)lag) * 2;
			double sc = match_score(tmpl, cand, flen, 1);
			if (sc > best_score) {
				best_score = sc;
				best_lag = lag;
			}
		}
	}
	return best_lag;
}

static int16_t clamp_i16(float v)
{
	if (v >  32767.0f) return  32767;
	if (v < -32768.0f) return -32768;
	return (int16_t)(v >= 0.0f ? v + 0.5f : v - 0.5f);
}

size_t astretch_insert(astretch_state *s, const int16_t *in, size_t frames,
                       int16_t *out, size_t out_cap)
{
	int flen, lag, i;
	const int16_t *src;

	if (!s || !in || !out || s->rate <= 0) return 0;
	if (frames < MIN_FADE_FRAMES) return 0;
	if (s->hist_len < (size_t)s->lag_max) return 0;
	if (out_cap < (size_t)s->lag_max) return 0;

	flen = (frames < (size_t)s->fade_len) ? (int)frames : s->fade_len;
	lag  = find_best_lag(s, in, flen);
	src  = s->hist + (s->hist_len - (size_t)lag) * 2;

	/* Crossfade from `in[0..flen-1]` (natural continuation of hist[E-1])
	 * into `hist[E-lag..E-lag+flen-1]`, then copy the rest of the pitch
	 * period up to `hist[E-1]` so the caller's `in[0]` follows seamlessly. */
	if (flen == s->fade_len) {
		for (i = 0; i < flen; i++) {
			float w = s->fade_w[i];
			float inv = 1.0f - w;
			out[i * 2]     = clamp_i16(inv * (float)in[i * 2]     + w * (float)src[i * 2]);
			out[i * 2 + 1] = clamp_i16(inv * (float)in[i * 2 + 1] + w * (float)src[i * 2 + 1]);
		}
	} else {
		for (i = 0; i < flen; i++) {
			double t = (double)(i + 1) / (double)(flen + 1);
			float w = (float)(0.5 * (1.0 - cos(M_PI * t)));
			float inv = 1.0f - w;
			out[i * 2]     = clamp_i16(inv * (float)in[i * 2]     + w * (float)src[i * 2]);
			out[i * 2 + 1] = clamp_i16(inv * (float)in[i * 2 + 1] + w * (float)src[i * 2 + 1]);
		}
	}

	if (lag > flen) {
		memcpy(out + flen * 2, src + flen * 2,
		       (size_t)(lag - flen) * 2 * sizeof(int16_t));
	}

	s->stretches++;
	s->extra_frames += (uint64_t)lag;
	return (size_t)lag;
}
