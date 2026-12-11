/* SPDX-License-Identifier: GPL-3.0-only */
/* See pcm_share.h. */
#include "pcm_share.h"

#include "audioout.h"
#include "pcmmix.h"
#include "platform.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MIX_RATE   48000
/* A pass: 10 ms mixed and written at a time, uisound's own slice */
#define MIX_SLICE  (MIX_RATE / 100)
/* What the device holds ahead of what is heard. The interface sounds' 40 ms
 * and a little more: the mix writes all the time it is open, so a press is
 * heard after this much on top of the headset's own delay, and a late pass
 * of a busy launcher must not run it dry. */
#define MIX_BUFFER_US 60000
#define MIX_BUFFER (MIX_RATE / 1000 * (MIX_BUFFER_US / 1000))
/* A fade to silence, for a hand-over, and a mute's both ways */
#define MIX_RAMP   (MIX_RATE / 100)
#define MIX_STEP   ((PCMMIX_UNITY + MIX_RAMP - 1) / MIX_RAMP)
#define MIX_FINISH (MIX_RATE / 1000 * PCM_SHARE_FINISH_MS)
#define MIX_INPUTS 4

static struct {
	SDL_mutex  *lock;
	SDL_cond   *cv;        /* room in a ring, a player in or out, the device's state */
	SDL_Thread *thread;
	pcm_out     out;       /* the device itself */
	char        at[64];    /* ...open on this; "" closed */
	bool        opening;   /* a player opens it, the lock let go */
	bool        closing;   /* ...or it is being let go, the same way */
	pcm_share  *in[MIX_INPUTS];
	int         n;
	bool        given;     /* handed over: nobody joins until taken back */
	int         left;      /* frames still to write before the device goes; -1 none */
	int         tail;      /* the silence that pushes the last sound out of the
	                        * device's buffer: the buffer it opened with */
	bool        let_finish;/* ...a hand-over: the players are heard until its fade */
	bool        muted;
	int         gain;      /* where the ramp is, 0 .. PCMMIX_UNITY */
} M = {
	.out = { .who = "mix", .rate = MIX_RATE, .buffer_us = MIX_BUFFER_US,
	         .samples = 512, .ahead = MIX_BUFFER, .poll_ms = 2, .tail_ms = 20 },
	.left = -1,
};

/* Made at the first player's open, with the thread; the launcher's main
 * thread only calls in after uisound_init and bgm_init, which open nothing */
static bool ready(void)
{
	static SDL_SpinLock once;
	bool ok;

	SDL_AtomicLock(&once);
	if (!M.lock) {
		M.lock = SDL_CreateMutex();
		M.cv = SDL_CreateCond();
	}
	ok = M.lock && M.cv;
	SDL_AtomicUnlock(&once);
	return ok;
}

/* Every joined player cut: its writes fail from here, and its ring is
 * dropped, so it closes (its own player's way out of a device gone) */
static void cut_all(void)
{
	int k;

	for (k = 0; k < M.n; k++) M.in[k]->cut = true;
}

/* The device let go, with the lock held on the way in and out. Never
 * drained: what is still in it is the buffer of silence written for this */
static void close_device(void)
{
	char was[64];

	snprintf(was, sizeof was, "%s", M.at);
	M.closing = true;
	SDL_UnlockMutex(M.lock);
	pcm_out_close(&M.out, false);
	SDL_LockMutex(M.lock);
	M.closing = false;
	M.at[0] = '\0';
	M.left = -1;
	M.let_finish = false;
	fprintf(stderr, "mix: %s let go%s\n", was, M.given ? ", handed over" : "");
	SDL_CondBroadcast(M.cv);
}

static int mixer(void *unused)
{
	static int32_t acc[2 * MIX_SLICE];
	static int16_t out[2 * MIX_SLICE];

	(void)unused;
	SDL_LockMutex(M.lock);
	for (;;) {
		int k, target;
		bool ok;

		if (!M.at[0] || M.closing) { SDL_CondWait(M.cv, M.lock); continue; }
		/* The last player gone: a buffer of silence, so what it played
		 * last is heard, then the device goes */
		if (!M.n && M.left < 0) M.left = M.tail;
		if (M.left == 0) { close_device(); continue; }

		memset(acc, 0, sizeof acc);
		/* A hand-over's players are heard until its fade is over; then
		 * only the silence after it, and they are cut */
		if (!M.let_finish || M.left > M.tail)
			for (k = 0; k < M.n; k++)
				if (!M.in[k]->cut)
					pcmmix_take(M.in[k]->ring, M.in[k]->cap, &M.in[k]->r, M.in[k]->w,
					            acc, MIX_SLICE);
		if (M.let_finish && M.left <= M.tail) cut_all();
		target = M.muted || (M.let_finish && M.left <= M.tail + MIX_RAMP)
		       ? 0 : PCMMIX_UNITY;
		pcmmix_out(acc, out, MIX_SLICE, &M.gain, target, MIX_STEP);
		if (M.left > 0) M.left = M.left > MIX_SLICE ? M.left - MIX_SLICE : 0;
		SDL_CondBroadcast(M.cv);            /* room in the rings */

		SDL_UnlockMutex(M.lock);
		ok = pcm_out_write(&M.out, out, MIX_SLICE);
		SDL_LockMutex(M.lock);
		if (!ok) {
			/* The headset went under it: every player closes, and opens
			 * again on its own retry, as on a device of its own */
			fprintf(stderr, "mix: %s stopped taking sound\n", M.at);
			cut_all();
			close_device();
		}
	}
	return 0;
}

/* ---- a player's side ------------------------------------------------------- */

bool pcm_share_open(pcm_share *s, const char *dev)
{
	char msg[160];
	bool ok;

	s->joined = false;
	if (aout_device_mixed(dev)) return pcm_out_open(&s->out, dev);
	if (s->out.rate != MIX_RATE || !ready()) return false;
	if (!s->ring) {
		s->cap = (int)((long long)MIX_RATE * s->out.buffer_us / 1000000);
		s->ring = malloc((size_t)s->cap * 2 * sizeof *s->ring);
		if (!s->ring) return false;
	}
	SDL_LockMutex(M.lock);
	/* Another device still going - its last player left, its silence
	 * written - is waited out; one still played into is a route the
	 * players are moving off, and this one tries again. */
	while (!M.given && (M.opening || M.closing || (M.at[0] && strcmp(M.at, dev) && !M.n)))
		SDL_CondWait(M.cv, M.lock);
	if (M.given || (M.at[0] && strcmp(M.at, dev))) {
		snprintf(msg, sizeof msg, "%s: %s is not the launcher's now", s->out.who, dev);
		SDL_UnlockMutex(M.lock);
		if (strcmp(msg, s->out.said)) fprintf(stderr, "%s\n", msg);
		snprintf(s->out.said, sizeof s->out.said, "%s", msg);
		return false;
	}
	if (!M.at[0]) {
		M.opening = true;
		M.out.join = aout_device_joined(dev);
		M.out.resident = M.out.join ? plat_resident_pid() : -1;
		SDL_UnlockMutex(M.lock);
		ok = pcm_out_open(&M.out, dev);
		SDL_LockMutex(M.lock);
		M.opening = false;
		if (ok) {
			snprintf(M.at, sizeof M.at, "%s", dev);
			M.gain = 0;                     /* in from silence */
			M.left = -1;
			M.let_finish = false;
			M.tail = M.out.held > MIX_BUFFER ? (int)M.out.held : MIX_BUFFER;
		}
		SDL_CondBroadcast(M.cv);
		if (ok && !M.thread && !(M.thread = SDL_CreateThread(mixer, "zyperos-mix", NULL))) {
			fprintf(stderr, "mix: no thread: %s\n", SDL_GetError());
			close_device();
			ok = false;
		}
		/* Handed over while it opened: let go again at once, nothing
		 * written to it yet */
		if (ok && M.given) close_device();
		if (!ok || M.given) {
			SDL_UnlockMutex(M.lock);
			return false;
		}
	}
	if (M.n == MIX_INPUTS) { SDL_UnlockMutex(M.lock); return false; }
	s->r = s->w = 0;
	s->cut = false;
	s->joined = true;
	M.in[M.n++] = s;
	if (!M.let_finish) M.left = -1;         /* a last player's silence called off */
	SDL_CondBroadcast(M.cv);
	SDL_UnlockMutex(M.lock);
	snprintf(msg, sizeof msg, "%s: %s, in the launcher's mix", s->out.who, dev);
	if (strcmp(msg, s->out.said)) fprintf(stderr, "%s\n", msg);
	snprintf(s->out.said, sizeof s->out.said, "%s", msg);
	return true;
}

bool pcm_share_write(pcm_share *s, const int16_t *buf, int frames)
{
	if (!s->joined) return pcm_out_write(&s->out, buf, frames);
	SDL_LockMutex(M.lock);
	while (frames > 0 && !s->cut) {
		int k = pcmmix_put(s->ring, s->cap, &s->w, s->r, buf, frames);

		if (!k) { SDL_CondWait(M.cv, M.lock); continue; }
		buf += 2 * k;
		frames -= k;
	}
	SDL_UnlockMutex(M.lock);
	return frames <= 0;
}

/* What the player wrote and the mix has not taken: what it paces itself by
 * (uisound's UIS_AHEAD). The device's own buffer is the mix's. */
long pcm_share_delay(pcm_share *s)
{
	long d;

	if (!s->joined) return pcm_out_delay(&s->out);
	SDL_LockMutex(M.lock);
	d = (long)(s->w - s->r);
	SDL_UnlockMutex(M.lock);
	return d;
}

void pcm_share_close(pcm_share *s, bool drain)
{
	int k;

	if (!s->joined) { pcm_out_close(&s->out, drain); return; }
	SDL_LockMutex(M.lock);
	while (drain && !s->cut && s->w != s->r && M.at[0]) SDL_CondWait(M.cv, M.lock);
	for (k = 0; k < M.n; k++)
		if (M.in[k] == s) {
			memmove(M.in + k, M.in + k + 1, (size_t)(M.n - k - 1) * sizeof *M.in);
			M.n--;
			break;
		}
	s->joined = false;
	SDL_CondBroadcast(M.cv);
	SDL_UnlockMutex(M.lock);
}

/* ---- the main thread's side ------------------------------------------------- */

bool pcm_share_hand_over(unsigned wait_ms)
{
	Uint32 until;
	bool let_go;

	if (!ready()) return true;
	SDL_LockMutex(M.lock);
	if (!M.given && (M.at[0] || M.opening))
		fprintf(stderr, "mix: handing %s over\n", M.at[0] ? M.at : "the headset");
	M.given = true;
	if (M.at[0] && !M.closing && !M.let_finish) {
		int left = M.n ? MIX_FINISH + M.tail : M.tail;

		if (M.left < 0 || M.left > left) M.left = left;
		M.let_finish = M.n > 0;
		SDL_CondBroadcast(M.cv);
	}
	until = SDL_GetTicks() + wait_ms;
	while ((M.at[0] || M.opening || M.closing) && (int)(until - SDL_GetTicks()) > 0)
		SDL_CondWaitTimeout(M.cv, M.lock, until - SDL_GetTicks());
	let_go = !M.at[0] && !M.opening && !M.closing;
	SDL_UnlockMutex(M.lock);
	if (!let_go) fprintf(stderr, "mix: the headset not let go in %u ms\n", wait_ms);
	return let_go;
}

void pcm_share_take_back(void)
{
	if (!ready()) return;
	SDL_LockMutex(M.lock);
	if (M.given) fprintf(stderr, "mix: the headset is the launcher's again\n");
	M.given = false;
	SDL_UnlockMutex(M.lock);
}

bool pcm_share_holding(void)
{
	bool h;

	if (!ready()) return false;
	SDL_LockMutex(M.lock);
	h = M.at[0] || M.opening || M.closing;
	SDL_UnlockMutex(M.lock);
	return h;
}

void pcm_share_mute(bool on)
{
	if (!ready()) return;
	SDL_LockMutex(M.lock);
	M.muted = on;
	SDL_UnlockMutex(M.lock);
}
