/* SPDX-License-Identifier: GPL-3.0-only */
/* See mp4lock.h. */
#include "mp4lock.h"

bool mp4lock_passes(in_button b)
{
	return b == IN_VOLUP || b == IN_VOLDN;
}

void mp4lock_engage(mp4lock *l, unsigned now, bool pair_down)
{
	l->locked = true;
	l->armed = !pair_down;
	l->held_from = 0;
	/* Lit at once, so locking is seen to happen and the way out is read. */
	l->lit_until = now + MP4_SHOW_MS;
	l->vol_until = now;
	l->now = now;
}

bool mp4lock_step(mp4lock *l, unsigned now, const bool down[IN_COUNT],
                  const bool pressed[IN_COUNT])
{
	bool a = down[MP4_UNLOCK_A], b = down[MP4_UNLOCK_B];
	int k;

	l->now = now;
	if (!l->locked) return false;
	/* A volume key, pressed or still held: the bar's whole life from now.
	 * Pressed as well as down, for a tap let go inside one pass. Any other
	 * key pressed: the way out, for a moment, from now. */
	for (k = 0; k < IN_COUNT; k++) {
		if (mp4lock_passes((in_button)k) && (down[k] || pressed[k]))
			l->vol_until = now + MP4_VOLUME_LIT_MS;
		else if (!mp4lock_passes((in_button)k) && pressed[k])
			l->lit_until = now + MP4_SHOW_MS;
	}
	/* POWER with music: down, or its hold done, lights the lock screen and
	 * how to turn off for as long as the pill shows, as a volume key does
	 * for its bar (a press with music is no press until its hold is done) */
	if (l->music && (down[IN_POWER] || pressed[IN_POWER]))
		l->vol_until = now + MP4_VOLUME_LIT_MS;
	if (!a && !b) l->armed = true;
	if (!l->armed || !a || !b) {
		l->held_from = 0;
		return false;
	}
	if (!l->held_from) l->held_from = now ? now : 1;
	if (now - l->held_from >= (l->hold_ms ? l->hold_ms : MP4_UNLOCK_MS)) {
		l->locked = false;
		l->held_from = 0;
		return true;
	}
	return false;
}

float mp4lock_progress(const mp4lock *l)
{
	float k;

	if (!l->locked || !l->held_from) return 0;
	k = (float)(l->now - l->held_from) / (float)(l->hold_ms ? l->hold_ms : MP4_UNLOCK_MS);
	return k < 0 ? 0 : k > 1 ? 1 : k;
}

bool mp4lock_lit(const mp4lock *l)
{
	return l->locked && (l->held_from || (int)(l->lit_until - l->now) > 0);
}

bool mp4lock_awake(const mp4lock *l)
{
	return mp4lock_lit(l) || (l->locked && (int)(l->vol_until - l->now) > 0);
}

unsigned mp4lock_next(const mp4lock *l)
{
	unsigned next = (unsigned)-1;

	if (!l->locked) return next;
	if (l->held_from) return 0;                  /* the bar moves */
	if ((int)(l->lit_until - l->now) > 0) next = l->lit_until - l->now;
	if ((int)(l->vol_until - l->now) > 0 && l->vol_until - l->now < next)
		next = l->vol_until - l->now;
	return next;
}

mp4c_said mp4chord_step(mp4chord *c, const bool down[IN_COUNT],
                        const bool pressed[IN_COUNT])
{
	/* Pressed as well as down, for a tap let go inside one pass */
	bool a = down[MP4_UNLOCK_A] || pressed[MP4_UNLOCK_A];
	bool b = down[MP4_UNLOCK_B] || pressed[MP4_UNLOCK_B];

	if (a && b && (pressed[MP4_UNLOCK_A] || pressed[MP4_UNLOCK_B])) {
		c->select = c->start = false;
		return MP4C_LOCK;
	}
	if (pressed[MP4_UNLOCK_A] && !b) c->select = true;
	if (pressed[MP4_UNLOCK_B] && !a) c->start = true;
	if (c->select && !down[MP4_UNLOCK_A]) {
		c->select = false;
		return MP4C_SELECT;
	}
	if (c->start && !down[MP4_UNLOCK_B]) {
		c->start = false;
		return MP4C_START;
	}
	return MP4C_NONE;
}
