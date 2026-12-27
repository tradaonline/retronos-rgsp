/* SPDX-License-Identifier: GPL-3.0-only */
/* Pitch-preserving lag-matched overlap-add time-stretch for Diatom's audio
 * path (src/audio.c).
 *
 * When a GPU-rendered core (PSP, Dreamcast, N64, Saturn) dips briefly to
 * ~70-98% speed, dynamic rate control (+-0.5%) saturates and the ALSA ring
 * drains to zero, producing hard underrun clicks. Inserting one waveform-
 * matched pitch period (7-20 ms) with a raised-cosine crossfade when the
 * queue falls below its low-water mark keeps the sink fed without dropping
 * pitch or adding latency at full speed.
 *
 * Allocation-free: all state lives in astretch_state (BSS in audio.c), so
 * the frame loop keeps its zero-allocation guarantee (tools/allocwatch.c). */
#ifndef DIATOM_ASTRETCH_H
#define DIATOM_ASTRETCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Sized for up to 48 kHz: 20 ms max lag (960 frames) + 4 ms fade (192) +
 * headroom so history always covers lag_max + fade. */
#define ASTRETCH_MAX_RATE  48000
#define ASTRETCH_MAX_LAG   ((ASTRETCH_MAX_RATE * 20) / 1000)   /* 960 frames */
#define ASTRETCH_MAX_FADE  ((ASTRETCH_MAX_RATE * 4)  / 1000)   /* 192 frames */
#define ASTRETCH_HIST_CAP  2048

typedef struct {
	int      rate;
	int      lag_min;
	int      lag_max;
	int      fade_len;
	size_t   hist_len;
	int16_t  hist[ASTRETCH_HIST_CAP * 2];
	float    fade_w[ASTRETCH_MAX_FADE];
	uint64_t stretches;
	uint64_t extra_frames;
} astretch_state;

/* Reset state and precompute the raised-cosine crossfade table for `rate` Hz
 * (clamped to [8000, ASTRETCH_MAX_RATE]). */
void astretch_init(astretch_state *s, int rate);

/* Append `frames` stereo int16 frames to the rolling history without altering
 * them. Used at 100% speed so history is warm if the core dips later. */
void astretch_observe(astretch_state *s, const int16_t *in, size_t frames);

/* Synthesize one pitch-matched splice block into `out` (capacity `out_cap`
 * stereo frames, must be >= ASTRETCH_MAX_LAG) to be emitted immediately
 * BEFORE `in[0..frames-1]`.
 *
 * Seam guarantee: `out[0]` continues smoothly from `hist[hist_len-1]` via a
 * raised-cosine crossfade out of `in[0..f-1]` into `hist[E-L..E-L+f-1]`, and
 * `out[L-1]` ends at `hist[E-1]`, which `in[0]` continues seamlessly.
 *
 * Returns the number of frames written to `out` (in [lag_min, lag_max]), or 0
 * when history is not yet warm or `frames` is too short to crossfade. Does
 * NOT update `hist`; the caller follows with astretch_observe(s, in, frames)
 * once `out` and `in` are emitted. */
size_t astretch_insert(astretch_state *s, const int16_t *in, size_t frames,
                       int16_t *out, size_t out_cap);

#endif
